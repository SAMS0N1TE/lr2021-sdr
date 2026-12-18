#include "board_profile.h"
#include <stdlib.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#else
#define CONFIG_LRIQ_LILYGO 1
#define CONFIG_LRIQ_RESET 5
#define CONFIG_LRIQ_BUSY 6
#define CONFIG_LRIQ_IRQ -1
#define CONFIG_LRIQ_IRQ_DIO 9
#define CONFIG_LRIQ_SCLK 2
#define CONFIG_LRIQ_MOSI 3
#define CONFIG_LRIQ_MISO 4
#define CONFIG_LRIQ_CS 24
#define CONFIG_LRIQ_SDA 7
#define CONFIG_LRIQ_SCL 8
#define CONFIG_LRIQ_TCXO 1
#define CONFIG_LRIQ_TCXO_VOLTAGE 7
#define CONFIG_LRIQ_TCXO_TICKS 32768
#define CONFIG_LRIQ_RFSW 1
#define CONFIG_LRIQ_FREQ_PPB 0
#endif
#include "lr2021_iq_dev.h"

/* LilyGO T-Beam 1W2 (XY16E3A module): DIO8 high only in sub-GHz TX (SP2T to
 * the 1 W PA), DIO6 high in 2.4 GHz RX (CB5337 LNA), DIO7 high in 2.4 GHz TX.
 * Sub-GHz RX leaves every DIO low; standby and sleep are all low too. */
static void tbeam1w_rfsw(board_profile *p)
{
    p->rfsw_count=3;
    p->rfsw[0]=(board_rfsw){6,0x08,3}; p->rfsw[1]=(board_rfsw){7,0x10,3};
    p->rfsw[2]=(board_rfsw){8,0x04,3};
}
void board_profile_defaults(board_profile *p)
{
    memset(p,0,sizeof(*p));
#ifdef CONFIG_LRIQ_LILYGO
    p->xl9535=1;
#endif
#ifdef CONFIG_LRIQ_RESET_HIGH
    p->reset_high=!p->xl9535;
#endif
    p->reset=CONFIG_LRIQ_RESET; p->busy=CONFIG_LRIQ_BUSY;
    p->irq=CONFIG_LRIQ_IRQ; p->irq_dio=p->irq<0?-1:CONFIG_LRIQ_IRQ_DIO;
    p->sclk=CONFIG_LRIQ_SCLK; p->mosi=CONFIG_LRIQ_MOSI;
    p->miso=CONFIG_LRIQ_MISO; p->cs=CONFIG_LRIQ_CS;
    p->sda=CONFIG_LRIQ_SDA; p->scl=CONFIG_LRIQ_SCL;
#ifdef CONFIG_LRIQ_TCXO
    p->tcxo=1;
#endif
    p->tcxo_voltage=CONFIG_LRIQ_TCXO_VOLTAGE; p->tcxo_ticks=CONFIG_LRIQ_TCXO_TICKS;
#ifdef CONFIG_LRIQ_RFSW
    p->rfsw_count=4;
    /* LilyGO T-Display-P4 LR2021 carrier: DIO8 high in RX LF and TX LF (the LF
     * transmit path needs it, 0x06), DIO6 high in RX HF, DIO7 high in TX HF and
     * DIO10 high in RX HF and TX HF. A 2440 MHz burst measured 48 dB over the
     * floor on a HackRF with DIO7 and DIO10 in TX HF, and nothing without them. */
#ifdef CONFIG_LRIQ_RFSW_TBEAM1W
    tbeam1w_rfsw(p);
#else
    p->rfsw[0]=(board_rfsw){6,0x08,3}; p->rfsw[1]=(board_rfsw){7,0x10,3};
    p->rfsw[2]=(board_rfsw){8,0x06,3}; p->rfsw[3]=(board_rfsw){10,0x18,3};
#endif
#endif
    p->freq_ppb=CONFIG_LRIQ_FREQ_PPB;
}
const char *board_profile_preset(board_profile *p, const char *name)
{
    const bool lilygo=!strcmp(name,"lilygo"), tbeam=!strcmp(name,"tbeam1w");
    if(!lilygo && !tbeam && strcmp(name,"core2021-xf")) return "preset: lilygo, tbeam1w or core2021-xf";
    const int32_t ppb=p->freq_ppb;
    memset(p,0,sizeof(*p));
    p->irq=p->irq_dio=-1; p->sda=7; p->scl=8;
    p->tcxo_voltage=7; p->tcxo_ticks=32768; p->freq_ppb=ppb;
    if(tbeam) {
        /* LilyGO T-Beam 1W2 (ESP32-S3): TCXO 3.0 V, IRQ DIO10 on GPIO1. Radio
         * power (GPIO40) and SD CS (GPIO10) are firmware settings, not profile. */
        p->reset=3; p->busy=38; p->sclk=13; p->mosi=11; p->miso=12; p->cs=15;
        p->irq=1; p->irq_dio=10; p->sda=8; p->scl=9;
        p->tcxo=1; p->tcxo_voltage=6; p->tcxo_ticks=64000;
        tbeam1w_rfsw(p);
    } else if(lilygo) {
        p->xl9535=1; p->reset=5; p->busy=6;
        p->sclk=2; p->mosi=3; p->miso=4; p->cs=24; p->tcxo=1; p->rfsw_count=4;
        p->rfsw[0]=(board_rfsw){6,0x08,3}; p->rfsw[1]=(board_rfsw){7,0x10,3};
        p->rfsw[2]=(board_rfsw){8,0x06,3}; p->rfsw[3]=(board_rfsw){10,0x18,3};
    } else {
        /* Waveshare Core2021-XF on an ESP32-P4-NANO: 32 MHz crystal, no TCXO,
         * IRQ not wired (polled over SPI). The module has no RF switch: each
         * band has its own antenna pad behind a passive match, so no table. */
        p->reset=23; p->busy=5; p->sclk=21; p->mosi=22; p->miso=4; p->cs=20;
    }
    return NULL;
}
static const char *gpio_reason(int pin, int tx, int rx)
{
#if defined(CONFIG_IDF_TARGET_ESP32S3)
    /* S3: 19/20 native USB, 26..32 flash, 33..37 octal PSRAM. */
    if(pin<0 || pin>48 || (pin>21 && pin<26)) return "GPIO must be 0..21 or 26..48";
    if(pin==19 || pin==20) return "GPIO is reserved for USB";
    if(pin>=26 && pin<=37) return "GPIO is reserved for flash and PSRAM";
#else
    /* P4 memory and HS USB pads have no GPIO numbers. */
    if(pin<0 || pin>54) return "GPIO must be 0..54; memory pads are unavailable";
    if(pin==26 || pin==27) return "GPIO is reserved for USB";
#endif
    if(pin==tx || pin==rx) return "GPIO is reserved for the console UART";
    return NULL;
}
const char *board_profile_validate(const board_profile *p, int tx, int rx)
{
    if(p->xl9535>1 || p->reset_high>1 || p->tcxo>1) return "invalid board flags";
    if(p->xl9535 && p->reset_high) return "XL9535 reset must be active low";
    const int stored[]={p->reset,p->sda,p->scl};
    for(unsigned i=0;i<sizeof(stored)/sizeof(stored[0]);i++) {
        const char *reason=gpio_reason(stored[i],tx,rx);
        if(reason) return reason;
    }
    int pins[9]={p->busy,p->sclk,p->mosi,p->miso,p->cs};
    unsigned n=5;
    if(p->xl9535) { pins[n++]=p->sda; pins[n++]=p->scl; }
    else pins[n++]=p->reset;
    if(p->irq!=-1) {
        if(p->irq_dio<5 || p->irq_dio>11) return "IRQ DIO must be 5..11";
        pins[n++]=p->irq;
    } else if(p->irq_dio!=-1) return "IRQ none requires no DIO";
    for(unsigned i=0;i<n;i++) {
        const char *reason=gpio_reason(pins[i],tx,rx);
        if(reason) return reason;
        for(unsigned j=0;j<i;j++) if(pins[i]==pins[j]) return "GPIO is used by another board signal";
    }
    if(p->tcxo_voltage>7) return "TCXO voltage code must be 0..7";
    if(p->freq_ppb>LR2021_IQ_FREQ_PPB_MAX || p->freq_ppb<-LR2021_IQ_FREQ_PPB_MAX)
        return "frequency correction must be -100..100 ppm";
    if(p->rfsw_count>BOARD_RFSW_MAX) return "RF switch table allows up to 6 entries";
    for(unsigned i=0;i<p->rfsw_count;i++) {
        const board_rfsw *r=&p->rfsw[i];
        if(r->dio<5 || r->dio>11) return "RF switch DIO must be 5..11";
        if(r->modes>31) return "RF switch mode bits must be 0..31";
        if(r->pull>3 || (r->dio==5 && r->pull!=2)) return "invalid sleep pull; DIO5 requires pull 2";
        if(p->irq>=0 && r->dio==p->irq_dio) return "DIO is assigned to IRQ";
        for(unsigned j=0;j<i;j++) if(r->dio==p->rfsw[j].dio) return "duplicate RF switch DIO";
    }
    return NULL;
}
static bool number(const char *s, uint32_t max, uint32_t *out)
{
    char *end;
    if(!*s || *s=='-' || *s=='+') return false;
    unsigned long long v=strtoull(s,&end,10);
    if(*end || v>max) return false;
    *out=(uint32_t)v; return true;
}
const char *board_profile_edit(board_profile *p, int argc, char **v)
{
    uint32_t a,b;
    if(argc==2 && !strcmp(v[0],"rfsw") && !strcmp(v[1],"clear")) {
        p->rfsw_count=0; memset(p->rfsw,0,sizeof(p->rfsw)); return NULL;
    }
    if(argc>=2 && !strcmp(v[0],"rfsw")) {
        if(!number(v[1],11,&a) || a<5) return "RF switch DIO must be 5..11";
        unsigned i=0;
        while(i<p->rfsw_count && p->rfsw[i].dio!=a) i++;
        if(argc==3 && !strcmp(v[2],"remove")) {
            if(i==p->rfsw_count) return "RF switch DIO is not in the table";
            memmove(&p->rfsw[i],&p->rfsw[i+1],(p->rfsw_count-i-1)*sizeof(p->rfsw[0]));
            memset(&p->rfsw[--p->rfsw_count],0,sizeof(p->rfsw[0])); return NULL;
        }
        if(argc!=7 && argc!=8) return "usage: board rfsw <dio> <standby> <rx_lf> <tx_lf> <rx_hf> <tx_hf> [pull]";
        board_rfsw r={(uint8_t)a,0,a==5?2:3};
        for(unsigned k=0;k<5;k++) {
            if(!number(v[k+2],1,&b)) return "RF switch levels must be 0 or 1";
            r.modes|=b<<k;
        }
        if(argc==8) {
            if(!number(v[7],3,&b)) return "sleep pull must be 0..3";
            r.pull=b;
        }
        if(i==BOARD_RFSW_MAX) return "RF switch table is full";
        p->rfsw[i]=r;
        if(i==p->rfsw_count) p->rfsw_count++;
        return NULL;
    }
    if(argc==2 && !strcmp(v[0],"preset")) return board_profile_preset(p,v[1]);
    if(argc<3 || strcmp(v[0],"set")) return "usage: board [set|rfsw|preset|save|default]";
    if(!strcmp(v[1],"ppm")) {
        int32_t ppb;
        if(argc!=3 || lr2021_iq_parse_ppm(v[2],&ppb))
            return "usage: board set ppm <-100..100>, up to 3 decimals, + when the reference runs fast";
        p->freq_ppb=ppb; return NULL;
    }
    if(!strcmp(v[1],"reset")) {
        if(argc==3 && !strcmp(v[2],"xl9535")) {
            p->xl9535=1; p->reset_high=0; return NULL;
        }
        if(argc!=5 || strcmp(v[2],"gpio") || !number(v[3],54,&a) ||
           (strcmp(v[4],"low") && strcmp(v[4],"high"))) return "usage: board set reset gpio <pin> <low|high>";
        p->xl9535=0; p->reset=a; p->reset_high=!strcmp(v[4],"high"); return NULL;
    }
    if(!strcmp(v[1],"irq")) {
        if(argc==3 && !strcmp(v[2],"none")) { p->irq=p->irq_dio=-1; return NULL; }
        if(argc!=6 || strcmp(v[2],"gpio") || strcmp(v[4],"dio") ||
           !number(v[3],54,&a) || !number(v[5],11,&b) || b<5)
            return "usage: board set irq none OR board set irq gpio <pin> dio <5..11>";
        p->irq=a; p->irq_dio=b; return NULL;
    }
    if(!strcmp(v[1],"tcxo")) {
        static const char *volts[]={"1.6","1.7","1.8","2.2","2.4","2.7","3.0","3.3"};
        if(argc==3 && !strcmp(v[2],"off")) { p->tcxo=0; return NULL; }
        if(argc==4 && !strcmp(v[2],"ticks") && number(v[3],UINT32_MAX,&a)) {
            p->tcxo_ticks=a; return NULL;
        }
        if(argc==3) for(unsigned i=0;i<8;i++) if(!strcmp(v[2],volts[i])) {
            p->tcxo=1; p->tcxo_voltage=i; return NULL;
        }
        return "TCXO: off, 1.6, 1.7, 1.8, 2.2, 2.4, 2.7, 3.0, 3.3 or ticks <0..4294967295>";
    }
    if(argc!=3 || !number(v[2],54,&a)) return "GPIO must be 0..54";
    int8_t *pin=NULL;
    if(!strcmp(v[1],"busy")) pin=&p->busy;
    if(!strcmp(v[1],"sclk")) pin=&p->sclk;
    if(!strcmp(v[1],"mosi")) pin=&p->mosi;
    if(!strcmp(v[1],"miso")) pin=&p->miso;
    if(!strcmp(v[1],"cs")) pin=&p->cs;
    if(!strcmp(v[1],"sda")) pin=&p->sda;
    if(!strcmp(v[1],"scl")) pin=&p->scl;
    if(!pin) return "unknown board setting";
    *pin=a; return NULL;
}
int board_profile_tcxo(const board_profile *p, board_write write, void *ctx)
{
    if(!p->tcxo) return 0;
    uint32_t t=p->tcxo_ticks;
    const uint8_t a[]={p->tcxo_voltage,t>>24,t>>16,t>>8,t};
    return write(ctx,0x0120,a,sizeof(a));
}
int board_profile_rfsw(const board_profile *p, board_write write, void *ctx)
{
    int e=0;
    for(unsigned i=0;!e && i<p->rfsw_count;i++) {
        uint8_t a[]={p->rfsw[i].dio,0x20|p->rfsw[i].pull};
        e=write(ctx,0x0112,a,2);
        a[1]=p->rfsw[i].modes;
        if(!e) e=write(ctx,0x0113,a,2);
    }
    return e;
}
