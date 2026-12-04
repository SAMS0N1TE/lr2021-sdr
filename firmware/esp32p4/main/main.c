#include "radio.h"
#include "board.h"
#include "bridge.h"
#include "wifi.h"
#include "debug.h"
#include "wiring.h"
#include "esp_system.h"
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_console.h"
#include "sdkconfig.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_ldo_regulator.h"

static uint8_t *recording;
static size_t stored, accepted;
static bool save, valid;
#define initialized radio_ready()   /* the selected radio */
static lr2021_iq_result result;
static int capture_result;
#define RECORDING_CAPACITY 52000u

static bool sink(void *ctx, const uint8_t *data, size_t n, uint64_t first)
{
    (void)ctx;
    if(first != accepted/4 || (n & 3)) return false;
    if(save) {
        if(n > RECORDING_CAPACITY-stored) return false;
        memcpy(recording+stored,data,n); stored+=n;
    }
    accepted+=n;
    return true;
}
static bool number(const char *s, unsigned long low, unsigned long high, unsigned long *out)
{
    char *end;
    unsigned long v=strtoul(s,&end,10);
    if(!*s || *end || v<low || v>high) return false;
    *out=v; return true;
}
static void summary(void)
{
    printf("lrfifo: bytes=%u max_level=%lu polls=%lu elapsed_us=%" PRIu64
        " flags=0x%02X result=%s recovery=%s\n", (unsigned)stored,
        (unsigned long)result.max_fifo_level,(unsigned long)result.polls,result.elapsed_us,
        result.fifo_flags,valid?"ESP_OK":"ESP_FAIL",result.recovery_error?"ESP_FAIL":"ESP_OK");
}
static int capture_cmd(int argc, char **argv)
{
    save=!strcmp(argv[0],"capture");
    unsigned long ms=save?100:3000;
    if(argc>2 || (argc==2 && !number(argv[1],1,save?100:3000,&ms))) {
        printf("usage: %s [1..%u milliseconds]\n",argv[0],save?100:3000); return 1;
    }
    valid=false; stored=accepted=0;
    if(!initialized) { puts("radio initialization failed; reset after checking wiring"); return 1; }
    if(save && !recording) {
        recording=heap_caps_malloc(RECORDING_CAPACITY,MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT);
        if(!recording) { puts("internal RAM allocation failed"); return 1; }
    }
    capture_result=lr2021_iq_stream_checked_fifo(radio_hal(),ms,1024,sink,NULL,&result);
    valid=!capture_result && !result.stopped_by_sink && result.validated_bytes==accepted;
    printf("check: accepted=%u elapsed_us=%" PRIu64 " peak=%lu service_gap_us=%" PRIu64
        " flags=%02X capture=%d recovery=%d rejected=%d result=%s\n",(unsigned)accepted,
        result.elapsed_us,(unsigned long)result.max_fifo_level,result.max_service_gap_us,
        result.fifo_flags,capture_result,result.recovery_error,result.stopped_by_sink,
        valid?"PASS":"FAIL");
    if(!save) valid=false; /* No recording was retained. */
    return capture_result || result.stopped_by_sink;
}
static uint32_t crc32(const uint8_t *p,size_t n)
{
    uint32_t c=0xFFFFFFFFu;
    while(n--) {
        c^=*p++;
        for(unsigned k=0;k<8;k++) c=(c>>1)^((0u-(c&1u))&0xEDB88320u);
    }
    return ~c;
}
static int dump_cmd(int argc,char **argv)
{
    (void)argv;
    if(argc!=1 || !valid || !stored) { puts("run a successful capture first"); return 1; }
    for(size_t off=0;off<stored;off+=64) {
        size_t n=stored-off; if(n>64)n=64;
        printf("lrfifo-hex: %u ",(unsigned)off);
        for(size_t i=0;i<n;i++) printf("%02X",recording[off+i]);
        putchar('\n');
        vTaskDelay(1);
    }
    printf("lrfifo-crc32: %08" PRIX32 " bytes=%u encoding=iq16le\n",crc32(recording,stored),(unsigned)stored);
    summary();
    return 0;
}
static int tune_cmd(int argc,char **argv)
{
    unsigned long hz;
    if(argc!=2 || !number(argv[1],150000000,960000000,&hz)) {
        puts("usage: tune <150000000..960000000 Hz>"); return 1;
    }
    valid=false;
    if(!initialized) return 1;
    int e=radio_configure(hz);
    printf("tune: %lu Hz result=%d\n",hz,e);
    return e;
}
static int info_cmd(int argc,char **argv)
{ (void)argc; (void)argv; return initialized?radio_info():1; }

static int retry_cmd(int argc, char **argv)
{
    unsigned long hz = 1000000;
    if(argc>2 || (argc==2 && !number(argv[1],1000000,16000000,&hz))) {
        puts("usage: radio-retry [1000000..16000000 Hz]");
        return 1;
    }
    if(initialized) {
        puts("radio is ready; use info or spiclk");
        return 1;
    }
    valid=false;
    int e=radio_retry((int)hz);
    if(!e) radio_info();
    return e;
}

/* `radio [a|b]`: both radios' state, or pick the one every other command uses. */
static int radio_cmd(int argc,char **argv)
{
    if(argc==2 && (!strcmp(argv[1],"a") || !strcmp(argv[1],"b") || !strcmp(argv[1],"A") || !strcmp(argv[1],"B"))) {
        const int i=(argv[1][0]|0x20)-'a';
        if(bridge_busy()) { puts("radio: a bridge session holds the radio"); return 1; }
        if(radio_select(i)) { printf("radio: this build has no radio %c\n",'A'+i); return 1; }
        valid=false;
        printf("radio: %c selected (%s)\n",'A'+i,radio_ready()?"ready":"not ready");
        return 0;
    }
    if(argc!=1) { puts("usage: radio [a|b]"); return 1; }
    for(int i=0;i<radio_count();i++) {
        printf("%c ",i==radio_selected()?'*':' ');
        radio_info_n(i);
    }
    return 0;
}

/* `dualcheck [ms]`: checked FIFO capture on both radios at once, A on core 1
 * and B on core 0, samples discarded. Proves both buses keep up together. */
typedef struct {
    int radio; unsigned long ms; size_t accepted; int capture;
    lr2021_iq_result result; SemaphoreHandle_t done;
} dual_job;
static bool dual_sink(void *ctx,const uint8_t *data,size_t n,uint64_t first)
{
    (void)data;
    dual_job *j=ctx;
    if(first!=j->accepted/4 || (n&3)) return false;
    j->accepted+=n;
    return true;
}
static void dual_task(void *arg)
{
    dual_job *j=arg;
    j->capture=lr2021_iq_stream_checked_fifo(radio_hal_n(j->radio),j->ms,1024,dual_sink,j,&j->result);
    xSemaphoreGive(j->done);
    vTaskDelete(NULL);
}
static int dualcheck_cmd(int argc,char **argv)
{
    unsigned long ms=1000;
    if(argc>2 || (argc==2 && !number(argv[1],1,3000,&ms))) { puts("usage: dualcheck [1..3000 milliseconds]"); return 1; }
    if(radio_count()<2) { puts("dualcheck: this build has one radio"); return 1; }
    if(!radio_ready_n(0) || !radio_ready_n(1)) {
        printf("dualcheck: both radios must be ready (A %s, B %s)\n",
            radio_ready_n(0)?"ready":"not ready",radio_ready_n(1)?"ready":"not ready");
        return 1;
    }
    if(bridge_busy()) { puts("dualcheck: a bridge session holds a radio"); return 1; }
    valid=false;
    static dual_job jobs[2];
    int fails=0;
    for(int i=0;i<2;i++) {
        memset(&jobs[i],0,sizeof(jobs[i]));
        jobs[i].radio=i; jobs[i].ms=ms;
        jobs[i].done=xSemaphoreCreateBinary();
        if(!jobs[i].done) { puts("dualcheck: no memory"); return 1; }
    }
    for(int i=0;i<2;i++)
        if(xTaskCreatePinnedToCore(dual_task,i?"lrdual_b":"lrdual_a",6144,&jobs[i],
               configMAX_PRIORITIES-2,NULL,i?0:1)!=pdPASS) {
            printf("dualcheck: task %c failed to start\n",'A'+i);
            jobs[i].capture=-1; xSemaphoreGive(jobs[i].done);
        }
    for(int i=0;i<2;i++) {
        xSemaphoreTake(jobs[i].done,portMAX_DELAY);
        vSemaphoreDelete(jobs[i].done);
        const dual_job *j=&jobs[i];
        const bool ok=!j->capture && !j->result.stopped_by_sink && j->result.validated_bytes==j->accepted;
        fails+=!ok;
        printf("dualcheck %c: accepted=%u elapsed_us=%" PRIu64 " peak=%lu service_gap_us=%" PRIu64
            " flags=%02X capture=%d recovery=%d rejected=%d result=%s\n",'A'+i,(unsigned)j->accepted,
            j->result.elapsed_us,(unsigned long)j->result.max_fifo_level,j->result.max_service_gap_us,
            j->result.fifo_flags,j->capture,j->result.recovery_error,j->result.stopped_by_sink,ok?"PASS":"FAIL");
    }
    printf("dualcheck: %s\n",fails?"FAIL":"PASS");
    return fails?1:0;
}

int uat_command(int argc,char **argv);
int xpond_command(int argc,char **argv);
int cell_command(int argc,char **argv);
int cellscan_command(int argc,char **argv);
int cellwatch_command(int argc,char **argv);
int btraw_command(int argc,char **argv);
int bthunt_command(int argc,char **argv);
int btself_command(int argc,char **argv);
static int wiring_cmd(int argc,char **argv)
{ (void)argc; (void)argv; puts("Rebooting; the wiring test runs first at boot."); fflush(stdout); esp_restart(); return 0; }

static int scan_cmd(int argc,char **argv)
{ (void)argc; (void)argv; wiring_scan(); puts("Rebooting to restore the radio pins."); fflush(stdout); vTaskDelay(pdMS_TO_TICKS(200)); esp_restart(); return 0; }

/* GPIO 39..48 sit in the pad domain fed by the P4's internal LDO 4 (the
 * Waveshare P4-NANO brings it out as ESP_LDO_VO4; the SD card needs it too).
 * Nothing turns it on by default: a radio with NSS on GPIO47 and BUSY on
 * GPIO48 answers only with LDO 4 held at 3.3 V. */
static void pad_power(void)
{
    bool need=false;
    for(int i=0;i<radio_count();i++) {
        if(board_status(i)) continue;
        const board_profile *p=board_active_n(i);
        const int pins[]={p->reset,p->busy,p->sclk,p->mosi,p->miso,p->cs,p->irq};
        for(unsigned k=0;k<sizeof(pins)/sizeof(pins[0]);k++) if(pins[k]>=39 && pins[k]<=48) need=true;
    }
    if(!need) return;
    static esp_ldo_channel_handle_t ldo;
    esp_ldo_channel_config_t c={.chan_id=4,.voltage_mv=3300};
    const int e=esp_ldo_acquire_channel(&c,&ldo);
    printf("pads: LDO 4 at 3.3 V for GPIO 39..48 result=%d\n",e);
    vTaskDelay(pdMS_TO_TICKS(5));
}

void app_main(void)
{
    board_load();
    pad_power();
    bool any=false;
    for(int i=0;i<radio_count();i++) {
        if(!board_status(i)) {
            printf("---- radio %c (%s) ----\n",'A'+i,i?"SPI3":"SPI2");
            wiring_probe(board_active_n(i));
        }
        const int e=radio_init_n(i);
        printf("LR2021-SDR capture and bridge firmware %s; radio %c init=%d\n",CONFIG_LRIQ_FW_VERSION,'A'+i,e);
        if(!e) { radio_info_n(i); any=true; }
    }
    /* Start on the first radio that answered. */
    radio_select(!radio_ready_n(0) && radio_ready_n(1) ? 1 : 0);
    if(radio_count()>1) printf("radio %c selected; `radio a|b` switches\n",'A'+radio_selected());
    esp_console_repl_config_t rc=ESP_CONSOLE_REPL_CONFIG_DEFAULT();
    rc.prompt="lriq> "; rc.task_stack_size=12288; rc.task_priority=configMAX_PRIORITIES-2;
    esp_console_repl_t *repl;
#if CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG
    esp_console_dev_usb_serial_jtag_config_t dc=ESP_CONSOLE_DEV_USB_SERIAL_JTAG_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_console_new_repl_usb_serial_jtag(&dc,&rc,&repl));
#else
    esp_console_dev_uart_config_t dc=ESP_CONSOLE_DEV_UART_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_console_new_repl_uart(&dc,&rc,&repl));
#endif
    const esp_console_cmd_t commands[]={
        {.command="board",.help="Show or stage board profile; save then reboot to apply",.func=board_command},
        {.command="gpioscan",.help="List free GPIOs driven from outside, then reboot",.func=scan_cmd},
        {.command="wiring",.help="Reboot and run the radio wiring test",.func=wiring_cmd},
        {.command="info",.help="Radio version and errors",.func=info_cmd},
        {.command="radio-retry",.help="Inspect GetVersion bytes and retry radio setup",.func=retry_cmd},
        {.command="tune",.help="Set receive frequency in Hz",.func=tune_cmd},
        {.command="capture",.help="Record 1..100 ms of checked IQ16 in internal RAM",.func=capture_cmd},
        {.command="check",.help="Check FIFO capture for 1..3000 ms; discard samples",.func=capture_cmd},
        {.command="dump",.help="Export the last valid capture as CRC-protected hex",.func=dump_cmd},
        {.command="spiclk",.help="Radio SPI clock and input delay (tuning)",.func=radio_spiclk_command},
        {.command="spibench",.help="Time radio bus transactions",.func=radio_spibench_command},
        {.command="antenna",.help="Antenna route on LilyGO boards: antenna [internal|external]",.func=radio_antenna_command},
        {.command="wifi",.help="Wi-Fi station and TCP bridge: wifi | wifi set <ssid> <password> | wifi clear",.func=wifi_command},
        {.command="bridge",.help="Serve the binary bridge protocol on this port until BYE",.func=bridge_command},
        {.command="radio",.help="Show both radios, or select one for every other command: radio [a|b]",.func=radio_cmd},
        {.command="dualcheck",.help="Checked FIFO capture on both radios at once for 1..3000 ms",.func=dualcheck_cmd},
        {.command="uat",.help="978 MHz UAT in GFSK packet mode: uat [s] [down|up] [a|b] [g0..g7]",.func=uat_command},
        {.command="xpond",.help="Live transponder: A receives f1, B re-sends at f1+shift: xpond <MHz> [shift] [s] [pPOWER]",.func=xpond_command},
        {.command="cell",.help="LTE PSS/SSS cell search at one centre: cell <MHz> [a|b] [gN]",.func=cell_command},
        {.command="cellscan",.help="LTE cell search over a range: cellscan <from> <to> [step kHz] [a|b] [gN]",.func=cellscan_command},
        {.command="cellwatch",.help="Both radios: B sweeps 600/700/850 MHz, A checks LTE PCI and GSM FCCH, alarms: cellwatch [secs] [swap] [base S]",.func=cellwatch_command},
        {.command="btraw",.help="GFSK 1 Mbps raw bits at a BR channel, LAP search: btraw <ch> [a|b] [secs] [syncN] [preN] [lenN]",.func=btraw_command},
        {.command="bthunt",.help="Both radios hunt classic Bluetooth LAPs: bthunt [secs] [chA] [chB] [hop S]",.func=bthunt_command},
        {.command="btself",.help="B sends synthetic BT access codes (2.4 GHz, -10 dBm), A hunts them: btself [ch] [secs] [pHALFDB]",.func=btself_command}
    };
    for(unsigned i=0;i<sizeof(commands)/sizeof(commands[0]);i++)
        ESP_ERROR_CHECK(esp_console_cmd_register(&commands[i]));
    if(any) debug_register();
    ESP_ERROR_CHECK(esp_console_start_repl(repl));
    if(any) wifi_start();
}
