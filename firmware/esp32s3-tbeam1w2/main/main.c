/* SPDX-License-Identifier: MIT */
/* LR2021 SDR bridge for the LilyGO T-Beam 1W2 (ESP32-S3 + LR2021), and with
 * sdkconfig.defaults.w16 for the Meshnology W16.
 *
 * Serves the bridge protocol (docs/bridge-protocol.md) on the S3's native USB
 * (USB Serial/JTAG), so the host client, lr2021_tcp (rtl_tcp) and
 * ExtIO_LR2021 (HDSDR) receive with this board. See this folder's README.
 *
 * Receive only. The board's sub-GHz path has a 1 W PA: TX upload is disabled
 * (no TX buffer, so TX_BEGIN answers EUNSUPPORTED and TX_COMMIT never runs).
 *
 * Console on the same USB port, one command per line:
 *   info              radio version and state
 *   hello             firmware name and version
 *   bridge [baud]     binary bridge on this port until BYE (baud ignored: USB)
 * The host client types `bridge <baud>` itself when it opens the port. */
#include "radio.h"
#include "board.h"
#include "lr2021_bridge_server.h"
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sdkconfig.h"
#include "driver/gpio.h"
#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

#define FW_VERSION "0.1.0"
#define TAG "sdr1w2"

/* ------------------------------------------------------------ bridge glue */
static lr2021_bridge_server server;
static SemaphoreHandle_t send_lock;
static TaskHandle_t worker_task, sender_task, drain_task;
static char board_id[32];
static atomic_bool active;

/* Spool: outgoing frames go into a PSRAM ring and a drain task writes them to
 * USB, so a short host stall waits in PSRAM. RX_DATA frames that do not fit are
 * dropped whole (the host sees the first_pair gap); responses wait for room. */
static uint8_t *spool;
static size_t spool_size;
static atomic_size_t spool_head, spool_tail;
static atomic_bool spool_failed;
static uint32_t spool_drops, spool_peak;

static int usb_send(const uint8_t *p, size_t n)
{
    while(n) {
        int w = usb_serial_jtag_write_bytes(p, n, pdMS_TO_TICKS(2000));
        if(w <= 0) return -1;
        p += w; n -= (size_t)w;
    }
    return 0;
}
static int spool_put(const uint8_t *p, size_t n)
{
    size_t h = atomic_load(&spool_head);
    for(int i = 0; spool_size - (h - atomic_load(&spool_tail)) < n; i++) {
        if(atomic_load(&spool_failed)) return -1;
        if(n >= 4 && p[3] == LR2021_BRIDGE_RX_DATA) { spool_drops++; return 0; }
        if(i >= 1000) return -1;
        vTaskDelay(pdMS_TO_TICKS(1));
    }
    size_t at = h % spool_size, first = spool_size - at < n ? spool_size - at : n;
    memcpy(spool + at, p, first);
    memcpy(spool, p + first, n - first);
    atomic_store(&spool_head, h + n);
    size_t used = h + n - atomic_load(&spool_tail);
    if(used > spool_peak) spool_peak = (uint32_t)used;
    xTaskNotifyGive(drain_task);
    return 0;
}
static void drain(void *arg)
{
    (void)arg;
    for(;;) {
        size_t t = atomic_load(&spool_tail), h = atomic_load(&spool_head);
        if(h == t || !atomic_load(&active)) { ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(10)); continue; }
        size_t at = t % spool_size, n = h - t;
        if(n > spool_size - at) n = spool_size - at;
        if(n > 16384) n = 16384;
        if(!atomic_load(&spool_failed) && usb_send(spool + at, n)) atomic_store(&spool_failed, true);
        atomic_store(&spool_tail, t + n);
    }
}
static int send_active(void *ctx, const uint8_t *p, size_t n)
{
    (void)ctx;
    if(!atomic_load(&active)) return -1;
    return spool ? spool_put(p, n) : usb_send(p, n);
}
static void send_take(void *ctx) { (void)ctx; xSemaphoreTake(send_lock, portMAX_DELAY); }
static void send_give(void *ctx) { (void)ctx; xSemaphoreGive(send_lock); }
static void wake(void *ctx) { (void)ctx; xTaskNotifyGive(worker_task); }
static int configure(void *ctx, const lr2021_iq_rx *rx, uint16_t *errors)
{
    (void)ctx;
    int e = radio_apply_n(0, rx, errors);
    if(!e) server.radio.rx = *rx;
    return e;
}
static void worker(void *arg)
{
    (void)arg;
    for(;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        lr2021_bridge_server_work(&server);
    }
}
static void sender(void *arg)
{
    (void)arg;
    for(;;) if(!lr2021_bridge_server_pump(&server)) vTaskDelay(1);
}
static int bridge_init(void)
{
    if(worker_task) return 0;
    send_lock = xSemaphoreCreateMutex();
    if(!send_lock) return -1;
    for(spool_size = 4u << 20; spool_size >= 65536 && !spool; spool_size /= 2)
        spool = heap_caps_malloc(spool_size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if(!spool) spool_size = 0;
    if(spool && xTaskCreatePinnedToCore(drain, "lrb_drain", 4096, NULL, 9, &drain_task, 0) != pdPASS) {
        heap_caps_free(spool); spool = NULL; spool_size = 0;
    }
    uint8_t mac[6] = {0};
    esp_efuse_mac_get_default(mac);
    snprintf(board_id, sizeof(board_id), CONFIG_LRIQ_BOARD_ID "-%02x%02x%02x%02x%02x%02x",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    /* The radio worker busy-polls the FIFO on core 1, where nothing else runs. */
    if(xTaskCreatePinnedToCore(worker, "lrb_radio", 8192, NULL, configMAX_PRIORITIES - 2, &worker_task, 1) != pdPASS)
        return -1;
    if(xTaskCreatePinnedToCore(sender, "lrb_send", 6144, NULL, 10, &sender_task, 0) != pdPASS)
        return -1;
    return 0;
}

static int bridge_session(void)
{
    lr2021_iq_dev *d = radio_dev_n(0);
    const lr2021_bridge_io io = {.send=send_active, .lock=send_take, .unlock=send_give, .wake=wake};
    /* No TX capabilities and no TX buffer: receive only (1 W PA on this board). */
    const lr2021_bridge_radio radio = {.hal=radio_hal_n(0), .board=radio_board_n(0),
        .configure=configure, .rx=d->rx, .rom_major=(uint8_t)d->profile.fw_major,
        .rom_minor=(uint8_t)d->profile.fw_minor,
        .caps=LR2021_BRIDGE_CAP_RX|LR2021_BRIDGE_CAP_LIVE_GAIN|LR2021_BRIDGE_CAP_RATE_250K|
              LR2021_BRIDGE_CAP_CS12|LR2021_BRIDGE_CAP_RAW_ROUTES|LR2021_BRIDGE_CAP_GAIN_READBACK,
        .name="lr2021-sdr " CONFIG_LRIQ_BOARD_ID " " FW_VERSION, .id=board_id};
    int e = lr2021_bridge_server_init(&server, &io, &radio, NULL, 0);
    if(!e) e = lr2021_bridge_server_tune(&server, 1020, 4096);
    if(!e) e = lr2021_bridge_server_gain_every(&server, 64);
    if(e) return e;
    atomic_store(&spool_head, 0); atomic_store(&spool_tail, 0); atomic_store(&spool_failed, false);
    spool_drops = spool_peak = 0;
    atomic_store(&active, true);
    static uint8_t in[2048];
    while(!lr2021_bridge_server_exit_requested(&server)) {
        int n = usb_serial_jtag_read_bytes(in, sizeof(in), pdMS_TO_TICKS(10));
        if(n > 0) lr2021_bridge_server_input(&server, in, (size_t)n);
        /* No DTR/carrier on USB Serial/JTAG: a host that vanishes without BYE
         * leaves the session open; its next `bridge` line is not seen here, but
         * its HELLO is answered, so a new host client simply carries on. */
    }
    lr2021_bridge_server_stop(&server);
    for(int i = 0; i < 300 && atomic_load(&server.busy); i++) vTaskDelay(pdMS_TO_TICKS(10));
    for(int i = 0; i < 100 && atomic_load(&server.head) != atomic_load(&server.tail); i++)
        vTaskDelay(pdMS_TO_TICKS(10));
    for(int i = 0; i < 300 && spool && !atomic_load(&spool_failed) &&
        atomic_load(&spool_head) != atomic_load(&spool_tail); i++) vTaskDelay(pdMS_TO_TICKS(10));
    send_take(NULL); atomic_store(&active, false); send_give(NULL);
    return 0;
}

static int bridge_command(void)
{
    if(!radio_ready()) { puts("lrbridge: radio not initialized"); return 1; }
    if(bridge_init()) { puts("lrbridge: no memory for the bridge"); return 1; }
    printf("lrbridge: usb\n");
    fflush(stdout);
    vTaskDelay(pdMS_TO_TICKS(50));
    esp_log_level_set("*", ESP_LOG_NONE);   /* nothing but frames on the line */
    int e = bridge_session();
    esp_log_level_set("*", ESP_LOG_INFO);
    printf("\r\nlrbridge: console; result=%d send_errors=%lu rx_crc_errors=%lu spool_peak=%lu spool_drops=%lu\n", e,
           (unsigned long)server.send_errors, (unsigned long)server.parser.crc_errors,
           (unsigned long)spool_peak, (unsigned long)spool_drops);
    return e ? 1 : 0;
}

/* ------------------------------------------------------------ console */
static void run_line(char *line)
{
    char *argv[4]; int argc = 0;
    for(char *t = strtok(line, " \t"); t && argc < 4; t = strtok(NULL, " \t")) argv[argc++] = t;
    if(!argc) return;
    if(!strcmp(argv[0], "bridge")) bridge_command();
    else if(!strcmp(argv[0], "info")) { if(radio_ready()) radio_info(); else puts("radio: not ready"); }
    else if(!strcmp(argv[0], "hello") || !strcmp(argv[0], "version"))
        printf("sdr1w2 %s: LR2021 SDR bridge for the " CONFIG_LRIQ_BOARD_NAME ", receive only; radio %s\n",
               FW_VERSION, radio_ready() ? "ready" : "not ready");
    else if(!strcmp(argv[0], "help"))
        puts("commands: info | hello | bridge (binary bridge until BYE; the host client sends it)");
    else printf("unknown command: %s (help)\n", argv[0]);
}
static void console(void)
{
    char line[96];
    unsigned n = 0;
    for(;;) {
        uint8_t ch;
        if(usb_serial_jtag_read_bytes(&ch, 1, portMAX_DELAY) != 1) continue;
        if(ch == '\r' || ch == '\n') {
            if(n) { line[n] = 0; run_line(line); n = 0; }
        } else if(ch == 8 || ch == 127) {
            if(n) n--;
        } else if(ch >= 32 && ch < 127) {
            if(n < sizeof(line) - 1) line[n++] = (char)ch;
        } else n = 0;   /* binary bytes (a host's HELLO probe) discard the line */
    }
}

/* T-Beam 1W2: GPIO40 powers the radio module and its PA supply; GPIO10 (SD CS,
 * no pull-up) must stay high or the card answers on the radio bus. The W16 has
 * neither, and its GPIO40 is a radio output. */
static void board_power(void)
{
#if CONFIG_LRIQ_HOLD_HIGH >= 0
    gpio_set_level(CONFIG_LRIQ_HOLD_HIGH, 1);
    gpio_config(&(gpio_config_t){.pin_bit_mask = 1ULL << CONFIG_LRIQ_HOLD_HIGH, .mode = GPIO_MODE_OUTPUT});
    gpio_set_level(CONFIG_LRIQ_HOLD_HIGH, 1);
#endif
#if CONFIG_LRIQ_PWR_EN >= 0
    gpio_set_level(CONFIG_LRIQ_PWR_EN, 1);
    gpio_config(&(gpio_config_t){.pin_bit_mask = 1ULL << CONFIG_LRIQ_PWR_EN, .mode = GPIO_MODE_OUTPUT});
    gpio_set_level(CONFIG_LRIQ_PWR_EN, 1);
    vTaskDelay(pdMS_TO_TICKS(20));
#endif
}

void app_main(void)
{
    usb_serial_jtag_driver_config_t uc = {.tx_buffer_size = 16384, .rx_buffer_size = 4096};
    usb_serial_jtag_driver_install(&uc);
    usb_serial_jtag_vfs_use_driver();
    setvbuf(stdout, NULL, _IOLBF, 0);

    board_power();
    /* board_load opens NVS read-only and never erases it, so settings left by
     * the board's other firmware survive a switch to this one and back. */
    board_load();
    int e = radio_init_n(0);
    if(!e) {
        radio_select(0);
        radio_info_n(0);
        /* FIFO sessions at 26.67 MHz once the TCXO runs; commands stay at 16. */
        radio_set_session_hz(26666666);
    }
    printf("sdr1w2 %s: LR2021 SDR bridge, " CONFIG_LRIQ_BOARD_NAME ", receive only; radio init=%d\n", FW_VERSION, e);
    console();
}
