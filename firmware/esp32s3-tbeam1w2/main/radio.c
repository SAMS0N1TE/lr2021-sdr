/* SPDX-License-Identifier: MIT */
#include "radio.h"
#include "board.h"
#include <stdio.h>
#include <string.h>
#include "sdkconfig.h"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "hal/spi_ll.h"
#include "esp_attr.h"
#include "driver/i2c_master.h"
#include "esp_timer.h"
#include "esp_rom_sys.h"
#include "nvs.h"
#include <stdlib.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

/* The ESP32-P4 side of lr2021_iq_dev: per radio one SPI bus and device, BUSY,
 * and reset by GPIO or (radio A on LilyGO) the XL9535. Radio A is on SPI2,
 * radio B on SPI3; nothing is shared, so the two can stream at the same time
 * from different cores. The device framing, status checks, setup and receive
 * configuration are the library's (src/lr2021_iq_dev.c). Console commands act
 * on the selected radio (`radio a|b`). */
#define SPI_PIECE 64
#define SPI_DMA_ALIGN 64
#define SPI_DMA_MIN 256
#define SPI_DMA_MAX 1024

typedef struct {
    int index;
    spi_host_device_t host;
    spi_device_handle_t spi;
    SemaphoreHandle_t mutex;
    const board_profile *board;
    lr2021_iq_dev dev;
    lr2021_iq_board chip_board;
    bool bus_owned, ready;
    int spi_hz, spi_delay_ns, init_error;
    int session_hz; /* FIFO session clock; 0 = spi_hz. Commands and recovery stay at spi_hz. */
    uint8_t *dma_tx, *dma_rx;
} radio_t;

static radio_t radios[BOARD_RADIOS] = {
    {.index=0, .host=SPI2_HOST, .spi_hz=CONFIG_LRIQ_SPI_HZ, .init_error=-1},
    {.index=1, .host=SPI3_HOST, .spi_hz=CONFIG_LRIQ_SPI_HZ, .init_error=-1},
};
static int selected;
static i2c_master_dev_handle_t xl;
static bool antenna_internal;
/* Register-path bounce buffers, one per radio: the two may run at once. */
static DRAM_ATTR uint32_t piece_buf[BOARD_RADIOS][SPI_PIECE / 4 + 1];
#define CUR (&radios[selected])

static int xl_output(unsigned pin, bool high)
{
    uint8_t reg = 2 + pin / 8, value;
    int e = i2c_master_transmit_receive(xl, &reg, 1, &value, 1, 100);
    if(e) return e;
    uint8_t w[2] = {reg, (value & ~(1u << (pin % 8))) | ((unsigned)high << (pin % 8))};
    e = i2c_master_transmit(xl, w, 2, 100);
    reg = 6 + pin / 8;
    if(!e) e = i2c_master_transmit_receive(xl, &reg, 1, &value, 1, 100);
    if(e) return e;
    w[0] = reg; w[1] = value & ~(1u << (pin % 8));
    return i2c_master_transmit(xl, w, 2, 100);
}
/* On the ESP32-P4 a DMA transaction whose buffer or length is not cache-line
 * aligned gets a bounce buffer, a copy and a cache sync each time (about 35-40
 * us), which held FIFO service near 1.3 MB/s. Outside a session the driver sends
 * 64-byte pieces with chip select held. Inside a session, with the bus owned,
 * a long FIFO read sends its cache-line multiple by DMA from aligned buffers and
 * the rest straight through the SPI registers, all under one chip select; other
 * frames use the registers only, one 64-byte piece at a time. */
static void IRAM_ATTR ll_piece(spi_dev_t *hw, uint32_t *buf, uint8_t *b, size_t m, bool keep)
{
    memcpy(buf, b, m);
    spi_ll_dma_rx_enable(hw, false);
    spi_ll_dma_tx_enable(hw, false);
    spi_ll_clear_int_stat(hw);
    spi_ll_enable_mosi(hw, true);
    spi_ll_enable_miso(hw, true);
    spi_ll_set_mosi_bitlen(hw, m * 8);
    spi_ll_set_miso_bitlen(hw, m * 8);
    spi_ll_master_keep_cs(hw, keep);
    spi_ll_write_buffer(hw, (const uint8_t *)buf, m * 8);
    spi_ll_apply_config(hw);
    spi_ll_user_start(hw);
    while(!spi_ll_usr_is_done(hw)) { }
    spi_ll_read_buffer(hw, (uint8_t *)buf, m * 8);
    memcpy(b, buf, m);
}
static int IRAM_ATTR bus_transfer(void *ctx, uint8_t *b, size_t n)
{
    radio_t *r = ctx;
    if(r->bus_owned) {
        spi_dev_t *hw = SPI_LL_GET_HW(r->host);
        size_t off = 0;
        /* TX FIFO writes (0x0002) stay on the registers: sent as one continuous
         * DMA burst they lost data and the packet underflowed. */
        if(n >= SPI_DMA_MIN && n <= SPI_DMA_MAX && r->dma_tx && !(b[0] == 0 && b[1] == 2)) {
            off = n & ~(size_t)(SPI_DMA_ALIGN - 1);
            memcpy(r->dma_tx, b, off);
            spi_transaction_t t = {.flags=SPI_TRANS_DMA_BUFFER_ALIGN_MANUAL |
                (off < n ? SPI_TRANS_CS_KEEP_ACTIVE : 0),
                .length=off*8, .tx_buffer=r->dma_tx, .rx_buffer=r->dma_rx};
            if(spi_device_polling_transmit(r->spi, &t)) return LR2021_IQ_IO;
            memcpy(b, r->dma_rx, off);
        }
        for(; off < n; off += SPI_PIECE) {
            const size_t m = n - off > SPI_PIECE ? SPI_PIECE : n - off;
            ll_piece(hw, piece_buf[r->index], b + off, m, off + m < n);
        }
        return 0;
    }
    if(spi_device_acquire_bus(r->spi, portMAX_DELAY)) return LR2021_IQ_IO;
    int e = 0;
    for(size_t off = 0; !e && off < n; off += SPI_PIECE) {
        const size_t m = n - off > SPI_PIECE ? SPI_PIECE : n - off;
        spi_transaction_t t = {.flags=off + m < n ? SPI_TRANS_CS_KEEP_ACTIVE : 0,
            .length=m*8, .tx_buffer=b+off, .rx_buffer=b+off};
        e = spi_device_polling_transmit(r->spi, &t);
    }
    spi_device_release_bus(r->spi);
    return e;
}
static int bus_busy(void *ctx) { radio_t *r = ctx; return gpio_get_level(r->board->busy); }
static int bus_reset(void *ctx, bool asserted)
{
    radio_t *r = ctx;
    bool level = asserted ? r->board->reset_high : !r->board->reset_high;
    return r->board->xl9535 ? xl_output(14, level) : gpio_set_level(r->board->reset, level);
}
static int add_device(radio_t *r, int hz);
/* Swap the bus device to another clock (caller holds the radio mutex). */
static int swap_clock(radio_t *r, int hz)
{
    int e = spi_bus_remove_device(r->spi);
    if(!e) e = add_device(r, hz);
    return e;
}
static int bus_fast(void *ctx, bool on)
{
    radio_t *r = ctx;
    if(on) {
        if(r->bus_owned) return LR2021_IQ_STATE;
        const bool two = r->session_hz && r->session_hz != r->spi_hz;
        int e = two ? swap_clock(r, r->session_hz) : 0;
        if(!e) e = spi_device_acquire_bus(r->spi, portMAX_DELAY);
        /* One driver transaction loads this device's clock, mode and chip select
         * into the peripheral before the register path takes over. */
        spi_transaction_t prime = {0};
        if(!e) e = spi_device_polling_transmit(r->spi, &prime);
        if(!e) r->bus_owned = true;
        else spi_device_release_bus(r->spi);
        return e;
    }
    if(r->bus_owned) {
        spi_device_release_bus(r->spi); r->bus_owned = false;
        if(r->session_hz && r->session_hz != r->spi_hz) return swap_clock(r, r->spi_hz);
    }
    return 0;
}
static void bus_lock(void *ctx) { radio_t *r = ctx; xSemaphoreTake(r->mutex, portMAX_DELAY); }
static void bus_unlock(void *ctx) { radio_t *r = ctx; xSemaphoreGive(r->mutex); }
static uint64_t bus_now(void *ctx) { (void)ctx; return esp_timer_get_time(); }
static void bus_sleep(void *ctx, unsigned us)
{
    (void)ctx;
    if(us >= 2000) vTaskDelay(pdMS_TO_TICKS(us / 1000));
    else esp_rom_delay_us(us);
}
static int add_device(radio_t *r, int hz)
{
    spi_device_interface_config_t sd = {.clock_speed_hz=hz, .mode=0,
        .spics_io_num=r->board->cs, .queue_size=1, .input_delay_ns=r->spi_delay_ns};
    return spi_bus_add_device(r->host, &sd, &r->spi);
}

int radio_count(void) { return board_status(1) == ESP_ERR_NOT_SUPPORTED ? 1 : 2; }
int radio_selected(void) { return selected; }
int radio_select(int i)
{
    if(i < 0 || i >= radio_count()) return LR2021_IQ_ARGUMENT;
    selected = i;
    board_edit_select(i);
    return 0;
}
bool radio_ready_n(int i) { return i >= 0 && i < BOARD_RADIOS && radios[i].ready; }
bool radio_ready(void) { return CUR->ready; }
int radio_init_error(int i) { return radios[i & 1].init_error; }
const lr2021_iq_hal *radio_hal_n(int i) { return &radios[i & 1].dev.hal; }
lr2021_iq_dev *radio_dev_n(int i) { return &radios[i & 1].dev; }
const lr2021_iq_board *radio_board_n(int i) { return &radios[i & 1].chip_board; }
const lr2021_iq_hal *radio_hal(void) { return &CUR->dev.hal; }
lr2021_iq_dev *radio_dev(void) { return &CUR->dev; }
const lr2021_iq_board *radio_board(void) { return &CUR->chip_board; }
int radio_spi_hz(void) { return CUR->spi_hz; }
static int set_spi_hz(radio_t *r, int hz)
{
    if(hz < 1000000 || hz > 30000000) return LR2021_IQ_ARGUMENT;
    if(!r->spi || !r->mutex) return LR2021_IQ_STATE;
    bus_lock(r);
    int e = r->bus_owned ? LR2021_IQ_STATE : spi_bus_remove_device(r->spi);
    if(!e) e = add_device(r, hz);
    if(!e) r->spi_hz = hz;
    bus_unlock(r);
    return e;
}
int radio_set_spi_hz(int hz) { return set_spi_hz(CUR, hz); }
/* FIFO session clock (0 = same as the command clock). 26.67 MHz measured good on
 * the T-Beam 1W2 once the TCXO runs; reset and recovery stay at spi_hz. */
int radio_set_session_hz(int hz)
{
    if(hz && (hz < 1000000 || hz > 30000000)) return LR2021_IQ_ARGUMENT;
    CUR->session_hz = hz;
    return 0;
}
int radio_session_hz(void) { return CUR->session_hz ? CUR->session_hz : CUR->spi_hz; }
int radio_apply_n(int i, const lr2021_iq_rx *rx, uint16_t *errors)
{
    radio_t *r = &radios[i & 1];
    int e = lr2021_iq_dev_configure(&r->dev, rx);
    if(errors) *errors = r->dev.errors;
    return e;
}
int radio_apply(const lr2021_iq_rx *rx, uint16_t *errors) { return radio_apply_n(selected, rx, errors); }
int radio_configure(uint32_t hz)
{
    lr2021_iq_rx rx = CUR->dev.rx;
    rx.frequency_hz = hz;
    return radio_apply(&rx, NULL);
}
/* LR2021 ROM version (GetVersion 0x0101). */
int radio_version_n(int i, uint8_t v[2])
{
    radio_t *r = &radios[i & 1];
    if(!r->ready) return LR2021_IQ_STATE;
    bus_lock(r);
    int e = r->dev.hal.read(&r->dev, 0x0101, v, 2);
    bus_unlock(r);
    return e;
}
int radio_info_n(int i)
{
    radio_t *r = &radios[i & 1];
    if(!r->ready) {
        printf("radio %c: not ready (init=%d)\n", 'A' + r->index, r->init_error);
        return 1;
    }
    lr2021_iq_dev *d = &r->dev;
    uint8_t v[2], err[2];
    bus_lock(r);
    int e = d->hal.read(d, 0x0101, v, 2);
    if(!e) e = d->hal.read(d, 0x0110, err, 2);
    bus_unlock(r);
    if(!e) printf("radio %c: LR2021 ROM %u.%u frequency=%lu bandwidth=%lu gain=%u boost=%u path=%u configured=%d "
        "errors=%02X%02X spi_khz=%d clock=%s ppb=%ld\n", 'A' + r->index, v[0], v[1],
        (unsigned long)d->rx.frequency_hz, (unsigned long)d->rx.bandwidth_hz, d->rx.gain_step, d->rx.boost,
        d->rx.path, d->profile.configured, err[0], err[1], r->spi_hz / 1000,
        d->board.tcxo ? "tcxo" : d->xtal_fallback ? "crystal (TCXO did not start)" : "crystal",
        (long)d->board.freq_ppb);
    return e;
}
int radio_info(void) { return radio_info_n(selected); }
static int open_radio(radio_t *r)
{
    const lr2021_iq_bus bus = {.context=r, .transfer=bus_transfer, .busy=bus_busy, .reset=bus_reset,
        .fast=bus_fast, .lock=bus_lock, .unlock=bus_unlock, .now_us=bus_now, .sleep_us=bus_sleep};
    const lr2021_iq_rx rx = {.frequency_hz=154785000, .bandwidth_hz=31250,
        .gain_step=0, .boost=0, .path=LR2021_IQ_PATH_AUTO};
    return lr2021_iq_dev_open(&r->dev, &bus, &r->chip_board, &rx);
}

static int init_one(radio_t *r)
{
    r->board = board_active_n(r->index);
    r->mutex = xSemaphoreCreateMutex();
    if(!r->mutex) return LR2021_IQ_IO;
    const board_profile *b = r->board;
    int e;
    if(b->xl9535) {
        i2c_master_bus_handle_t bus;
        i2c_master_bus_config_t bc = {.i2c_port=0, .sda_io_num=b->sda,
            .scl_io_num=b->scl, .clk_source=I2C_CLK_SRC_DEFAULT,
            .glitch_ignore_cnt=7, .flags.enable_internal_pullup=true};
        e = i2c_new_master_bus(&bc, &bus);
        if(e) return e;
        i2c_device_config_t dc = {.dev_addr_length=I2C_ADDR_BIT_LEN_7, .device_address=0x20, .scl_speed_hz=400000};
        e = i2c_master_bus_add_device(bus, &dc, &xl);
        if(!e) e = xl_output(0, false); /* 3.3 V rail */
        /* SKY13453 VCTL on XL9535 IO1: high is the internal antenna (RF1), low
         * the MMCX1 jack. Saved with `antenna`; MMCX1 unless set otherwise. */
        nvs_handle_t h; uint8_t internal = 0;
        if(!nvs_open("radio", NVS_READONLY, &h)) { nvs_get_u8(h, "ant_int", &internal); nvs_close(h); }
        antenna_internal = internal;
        if(!e) e = xl_output(1, antenna_internal);
    } else {
        e = gpio_set_direction(b->reset, GPIO_MODE_OUTPUT);
    }
    if(!e) e = gpio_set_direction(b->busy, GPIO_MODE_INPUT);
    if(!e && b->irq >= 0) e = gpio_set_direction(b->irq, GPIO_MODE_INPUT);
    if(e) return e;
    spi_bus_config_t sb = {.mosi_io_num=b->mosi, .miso_io_num=b->miso,
        .sclk_io_num=b->sclk, .quadwp_io_num=-1, .quadhd_io_num=-1, .max_transfer_sz=SPI_DMA_MAX};
    e = spi_bus_initialize(r->host, &sb, SPI_DMA_CH_AUTO);
    if(!e) {
        r->dma_tx = spi_bus_dma_memory_alloc(r->host, SPI_DMA_MAX, 0);
        r->dma_rx = spi_bus_dma_memory_alloc(r->host, SPI_DMA_MAX, 0);
        if(!r->dma_tx || !r->dma_rx) { free(r->dma_tx); free(r->dma_rx); r->dma_tx = r->dma_rx = NULL; }
    }
    if(!e) e = add_device(r, r->spi_hz);
    if(e) return e;
    r->chip_board = (lr2021_iq_board){.tcxo=b->tcxo, .tcxo_voltage=b->tcxo_voltage,
        .tcxo_ticks=b->tcxo_ticks, .rfsw_count=b->rfsw_count, .freq_ppb=b->freq_ppb};
    for(unsigned i = 0; i < b->rfsw_count && i < LR2021_IQ_RFSW_MAX; i++)
        r->chip_board.rfsw[i] = (lr2021_iq_rfsw){b->rfsw[i].dio, b->rfsw[i].modes, b->rfsw[i].pull};
    return open_radio(r);
}

int radio_init_n(int i)
{
    radio_t *r = &radios[i & 1];
    if(board_status(r->index)) { r->init_error = board_status(r->index); return r->init_error; }
    r->init_error = init_one(r);
    r->ready = !r->init_error;
    return r->init_error;
}
int radio_init(void) { return radio_init_n(selected); }

static int wait_for_radio(radio_t *r)
{
    const int64_t deadline = esp_timer_get_time() + 200000;
    while(bus_busy(r)) {
        if(esp_timer_get_time() >= deadline) return LR2021_IQ_TIMEOUT;
        esp_rom_delay_us(20);
    }
    return 0;
}

int radio_retry(int hz)
{
    radio_t *r = CUR;
    if(!r->spi || !r->mutex) return LR2021_IQ_STATE;
    int e = set_spi_hz(r, hz);
    if(e) return e;
    uint8_t command[2] = {0x01, 0x01}, reply[4] = {0};
    bus_lock(r);
    e = bus_reset(r, true);
    bus_sleep(r, 5000);
    if(!e) e = bus_reset(r, false);
    bus_sleep(r, 20000);
    const int busy = bus_busy(r);
    if(!e) e = wait_for_radio(r);
    if(!e) e = bus_transfer(r, command, sizeof(command));
    if(!e) e = wait_for_radio(r);
    if(!e) e = bus_transfer(r, reply, sizeof(reply));
    bus_unlock(r);
    printf("radio-retry %c: hz=%d busy=%d command_rx=%02X%02X "
        "version_reply=%02X%02X%02X%02X transfer=%d\n", 'A' + r->index,
        hz, busy, command[0], command[1], reply[0], reply[1], reply[2], reply[3], e);
    if(!e) e = open_radio(r);
    printf("radio-retry %c: init=%d rom=%u.%u errors=%04X\n", 'A' + r->index,
        e, r->dev.profile.fw_major, r->dev.profile.fw_minor, r->dev.errors);
    r->init_error = e;
    r->ready = !e;
    return e;
}

int radio_antenna_command(int argc, char **argv)
{
    const board_profile *board = CUR->board;
    if(argc == 2 && (!strcmp(argv[1], "internal") || !strcmp(argv[1], "external"))) {
        if(!board || !board->xl9535) { puts("antenna: this board has no LilyGO antenna switch"); return 1; }
        bool internal = !strcmp(argv[1], "internal");
        bus_lock(CUR);
        int e = xl_output(1, internal);
        bus_unlock(CUR);
        nvs_handle_t h;
        if(!e && !nvs_open("radio", NVS_READWRITE, &h)) {
            nvs_set_u8(h, "ant_int", internal); nvs_commit(h); nvs_close(h);
        }
        if(!e) antenna_internal = internal;
        printf("antenna: %s result=%d\n", antenna_internal ? "internal (RF1)" : "external (MMCX1)", e);
        return e;
    }
    if(argc == 1) {
        printf("antenna: %s; receive and transmit both use it. Do not transmit on MMCX1 with nothing fitted.\n",
               board && board->xl9535 ? (antenna_internal ? "internal (RF1)" : "external (MMCX1)") : "fixed");
        return 0;
    }
    puts("usage: antenna [internal|external]");
    return 1;
}

/* `spibench [count]`: time the radio bus as a FIFO session uses it (level read,
 * 256-byte FIFO read, 2-byte flag read), with the bus owned. For tuning only. */
int radio_spibench_command(int argc, char **argv)
{
    int n = argc > 1 ? atoi(argv[1]) : 200;
    if(n < 1 || n > 10000) { puts("usage: spibench [1..10000]"); return 1; }
    if(!CUR->ready) { puts("spibench: radio not ready"); return 1; }
    static uint8_t data[256];
    uint8_t two[2];
    lr2021_iq_dev *dev = &CUR->dev;
    bus_lock(CUR);
    int e = dev->hal.fast(dev, true);
    int64_t t0 = esp_timer_get_time();
    for(int i = 0; !e && i < n; i++) e = dev->hal.read(dev, 0x011C, two, 2);
    int64_t t1 = esp_timer_get_time();
    for(int i = 0; !e && i < n; i++) e = dev->hal.read_fifo(dev, data, 256);
    int64_t t2 = esp_timer_get_time();
    for(int i = 0; !e && i < n; i++) e = dev->hal.read_fifo(dev, data, 64);
    int64_t t3 = esp_timer_get_time();
    dev->hal.fast(dev, false);
    bus_unlock(CUR);
    double lv = (double)(t1 - t0) / n, f256 = (double)(t2 - t1) / n, f64 = (double)(t3 - t2) / n;
    printf("spibench %c: n=%d level_read=%.1f us fifo_read256=%.1f us (%.2f MB/s) fifo_read64=%.1f us (%.2f MB/s) "
           "per 1 KiB with a level read per 256 B: %.0f us (%.2f MB/s) spi_khz=%d result=%d\n", 'A' + selected,
           n, lv, f256, 256 / f256, f64, 64 / f64, 4 * (lv + f256), 1024 / (4 * (lv + f256)), CUR->spi_hz / 1000, e);
    return e;
}

/* `spiclk [hz [input_delay_ns]]`: radio SPI clock and MISO input delay, then a
 * GetVersion read as a check. For tuning only; not saved. */
int radio_spiclk_command(int argc, char **argv)
{
    radio_t *r = CUR;
    if(!r->spi) { puts("spiclk: radio bus not set up"); return 1; }
    if(argc > 1) {
        int hz = atoi(argv[1]);
        if(argc > 2) r->spi_delay_ns = atoi(argv[2]);
        if(argc > 4) r->session_hz = atoi(argv[4]);
        if(argc > 3) {
            /* Pad drive 0..3 on SCLK, MOSI and CS (S3 default 2). */
            int cap = atoi(argv[3]);
            if(cap < 0 || cap > 3) { puts("spiclk: drive 0..3"); return 1; }
            gpio_set_drive_capability(r->board->sclk, (gpio_drive_cap_t)cap);
            gpio_set_drive_capability(r->board->mosi, (gpio_drive_cap_t)cap);
            gpio_set_drive_capability(r->board->cs, (gpio_drive_cap_t)cap);
        }
        int e = set_spi_hz(r, hz);
        if(e) { printf("spiclk: %d Hz refused (%d)\n", hz, e); return 1; }
    }
    int actual = 0; spi_device_get_actual_freq(r->spi, &actual);
    uint8_t v[2] = {0};
    bus_lock(r);
    int e = r->dev.hal.read(&r->dev, 0x0101, v, 2);
    bus_unlock(r);
    printf("spiclk %c: actual_khz=%d session_khz=%d input_delay_ns=%d version=%u.%u result=%d\n", 'A' + r->index,
           actual, r->session_hz / 1000, r->spi_delay_ns, v[0], v[1], e);
    return e;
}
