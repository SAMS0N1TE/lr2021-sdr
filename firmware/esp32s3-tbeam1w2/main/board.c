#include "board.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sdkconfig.h"
#include "esp_err.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "soc/uart_pins.h"

static board_profile active[BOARD_RADIOS], pending[BOARD_RADIOS];
static int status[BOARD_RADIOS];
static int edit;
static bool storage_ready;
static const char *const version_key[BOARD_RADIOS]={"version","version_b"};
static const char *const profile_key[BOARD_RADIOS]={"profile","profile_b"};

static bool present(int i)
{
#if CONFIG_LRIQ_RADIO_B
    return i==0 || i==1;
#else
    return i==0;
#endif
}
static void defaults(int i, board_profile *p)
{
    board_profile_defaults(p);
#if CONFIG_LRIQ_RADIO_B
    if(i==1) {
        p->xl9535=0;
        p->reset=CONFIG_LRIQ_B_RESET; p->busy=CONFIG_LRIQ_B_BUSY;
        p->sclk=CONFIG_LRIQ_B_SCLK; p->mosi=CONFIG_LRIQ_B_MOSI;
        p->miso=CONFIG_LRIQ_B_MISO; p->cs=CONFIG_LRIQ_B_CS;
        p->irq=CONFIG_LRIQ_B_IRQ; p->irq_dio=p->irq<0?-1:CONFIG_LRIQ_IRQ_DIO;
        p->freq_ppb=CONFIG_LRIQ_B_FREQ_PPB;
    }
#else
    (void)i;
#endif
}
/* Every GPIO a profile drives or reads. */
static unsigned pins_of(const board_profile *p, int out[9])
{
    unsigned n=0;
    out[n++]=p->busy; out[n++]=p->sclk; out[n++]=p->mosi; out[n++]=p->miso; out[n++]=p->cs;
    if(p->xl9535) { out[n++]=p->sda; out[n++]=p->scl; } else out[n++]=p->reset;
    if(p->irq>=0) out[n++]=p->irq;
    return n;
}
static const char *validate(int i, const board_profile *p)
{
    int tx=-1,rx=-1;
#if CONFIG_ESP_CONSOLE_UART_DEFAULT
    tx=U0TXD_GPIO_NUM; rx=U0RXD_GPIO_NUM;
#elif CONFIG_ESP_CONSOLE_UART_CUSTOM
    tx=CONFIG_ESP_CONSOLE_UART_TX_GPIO; rx=CONFIG_ESP_CONSOLE_UART_RX_GPIO;
#endif
    const char *reason=board_profile_validate(p,tx,rx);
    if(reason) return reason;
    if(i==1 && p->xl9535) return "radio B needs a GPIO reset (no XL9535)";
    /* The two radios are on separate buses: no GPIO may be shared. */
    const int other=i^1;
    if(present(other) && !status[other]) {
        int a[9],b[9];
        unsigned na=pins_of(p,a), nb=pins_of(&active[other],b);
        for(unsigned x=0;x<na;x++) for(unsigned y=0;y<nb;y++)
            if(a[x]==b[y]) return i?"GPIO is used by radio A":"GPIO is used by radio B";
    }
    return NULL;
}
static int load_one(int i)
{
    defaults(i,&active[i]);
    nvs_handle_t h;
    int e=nvs_open("board",NVS_READONLY,&h);
    if(e==ESP_ERR_NVS_NOT_FOUND) e=0;
    else if(!e) {
        uint32_t version=0;
        board_profile saved;
        memset(&saved,0,sizeof(saved));
        size_t n=sizeof(saved);
        e=nvs_get_u32(h,version_key[i],&version);
        if(e==ESP_ERR_NVS_NOT_FOUND) e=-1;            /* nothing saved: defaults */
        else {
            if(!e && version!=1 && version!=2) e=ESP_ERR_INVALID_VERSION;
            if(!e) e=nvs_get_blob(h,profile_key[i],&saved,&n);
            /* Version 1 has no frequency correction: it loads as 0 ppm. */
            if(!e && n!=(version==1?BOARD_PROFILE_V1_SIZE:sizeof(saved))) e=ESP_ERR_INVALID_SIZE;
            if(!e && version==1) saved.freq_ppb=0;
            if(!e) {
                const char *reason=validate(i,&saved);
                if(reason) { printf("board %c: saved profile refused: %s\n",'A'+i,reason); e=ESP_ERR_INVALID_ARG; }
            }
            if(!e) active[i]=saved;
        }
        if(e==-1) e=0;
        nvs_close(h);
    }
    pending[i]=active[i];
    const char *reason=validate(i,&active[i]);
    if(reason) { printf("board %c: %s\n",'A'+i,reason); return ESP_ERR_INVALID_ARG; }
    if(e) printf("board %c: saved profile unavailable (%d); radio left off\n",'A'+i,e);
    return e;
}
const board_profile *board_active(void) { return &active[0]; }
const board_profile *board_active_n(int i) { return &active[i&1]; }
int board_status(int i) { return present(i)?status[i]:ESP_ERR_NOT_SUPPORTED; }
void board_edit_select(int i) { if(present(i)) edit=i; }
int board_load(void)
{
    storage_ready=false;
    for(int i=0;i<BOARD_RADIOS;i++) {
        status[i]=present(i)?ESP_FAIL:ESP_ERR_NOT_SUPPORTED;
        defaults(i,&active[i]); pending[i]=active[i];
    }
    int e=nvs_flash_init();
    if(e) {
        /* The defaults are this board, so the radio still starts. NVS is
         * left as it is (never erased): a board switched over from a firmware
         * with another partition layout keeps its data for the way back. */
        printf("board: NVS unavailable (%d); running on the built-in " CONFIG_LRIQ_BOARD_NAME " profile\n",e);
        for(int i=0;i<BOARD_RADIOS;i++) if(present(i)) status[i]=0;
        return 0;
    }
    storage_ready=true;
    status[0]=load_one(0);
    if(present(1)) status[1]=load_one(1);
    return status[0];
}
static void show(void)
{
    const board_profile *p=&pending[edit];
    printf("Radio %c (%s) pending board profile; board save then reboot to apply\n",
        'A'+edit,edit?"SPI3":"SPI2");
    if(p->xl9535) puts("reset xl9535 IO16 bit 14 low; rail IO0 low, antenna IO1 low");
    else printf("reset gpio %d %s\n",p->reset,p->reset_high?"high":"low");
    printf("busy %d sclk %d mosi %d miso %d cs %d sda %d scl %d\n",
        p->busy,p->sclk,p->mosi,p->miso,p->cs,p->sda,p->scl);
    if(p->irq<0) puts("irq none");
    else printf("irq gpio %d dio %d (reserved; capture uses polling)\n",p->irq,p->irq_dio);
    static const char *volts[]={"1.6","1.7","1.8","2.2","2.4","2.7","3.0","3.3"};
    printf("tcxo %s voltage_code %u ticks %lu%s\n",p->tcxo?volts[p->tcxo_voltage]:"off",
        p->tcxo_voltage,(unsigned long)p->tcxo_ticks,p->tcxo?"":" (crystal)");
    printf("ppm %s%ld.%03ld\n",p->freq_ppb<0?"-":"+",labs((long)p->freq_ppb)/1000,labs((long)p->freq_ppb)%1000);
    puts("rfsw dio standby rx_lf tx_lf rx_hf tx_hf pull");
    for(unsigned i=0;i<p->rfsw_count;i++) {
        const board_rfsw *r=&p->rfsw[i];
        printf("rfsw %u %u %u %u %u %u %u\n",r->dio,r->modes&1,(r->modes>>1)&1,
            (r->modes>>2)&1,(r->modes>>3)&1,(r->modes>>4)&1,r->pull);
    }
    printf("Pending differs from boot profile: %s\n",memcmp(&active[edit],p,sizeof(*p))?"yes":"no");
}
int board_command(int argc, char **argv)
{
    if(argc==1) { show(); return 0; }
    if(argc==2 && !strcmp(argv[1],"save")) {
        const char *reason=validate(edit,&pending[edit]);
        if(reason) { printf("board %c: %s\n",'A'+edit,reason); return 1; }
        if(!storage_ready) { puts("board: NVS unavailable; profile not saved"); return 1; }
        nvs_handle_t h;
        int e=nvs_open("board",NVS_READWRITE,&h);
        if(!e) {
            e=nvs_set_u32(h,version_key[edit],2);
            if(!e) e=nvs_set_blob(h,profile_key[edit],&pending[edit],sizeof(pending[edit]));
            if(!e) e=nvs_commit(h);
            nvs_close(h);
        }
        if(e) { printf("board: save failed (%d)\n",e); return 1; }
        printf("Board profile for radio %c saved; reboot to apply\n",'A'+edit); return 0;
    }
    board_profile next=pending[edit];
    const char *reason;
    if(argc==2 && !strcmp(argv[1],"default")) {
        defaults(edit,&next); reason=NULL;
    } else reason=board_profile_edit(&next,argc-1,argv+1);
    if(!reason) reason=validate(edit,&next);
    if(reason) { printf("board %c: %s\n",'A'+edit,reason); return 1; }
    pending[edit]=next;
    printf("Board profile for radio %c staged; board save then reboot to apply\n",'A'+edit);
    return 0;
}
