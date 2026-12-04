/* `uat [seconds] [down|up] [a|b] [gN] [fMHz] [self]`: UAT through the LR2021's
 * own GFSK packet engine. UAT is 1.041667 Mbit/s binary CPFSK, h = 0.6
 * (deviation 312.5 kHz), with a 36-bit sync word and no preamble: downlink
 * (aircraft) 0xEACDDA4E2, uplink (ground FIS-B) its complement 0x153225B1D. The
 * chip matches the 36-bit word itself (SetGfskSyncword takes a length in
 * bits), so the FIFO holds frame bytes aligned to the first data bit.
 *
 * Downlink frames: basic RS(30,18), long RS(48,34). Uplink: 552 bytes, six
 * RS(92,72) blocks interleaved byte by byte. GF(256), polynomial 0x187, first
 * root alpha^120 (dump978). Frames are reported when every syndrome is zero.
 *
 * `self` (ISM only, refused at 978): the other radio sends a long downlink
 * frame with a counter every 100 ms at -9 dBm while this one listens, which
 * checks the whole receive chain without a real aircraft.
 *
 * The run holds the radios, then reapplies their saved receive setup. */
#include "radio.h"
#include "rawlr.h"
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

#define UAT_HZ 978000000u
#define UAT_BPS 1041667u
#define UAT_DEV 312500u
#define UAT_RXBW 8u            /* 1538 kHz FSK filter, Table 11-4 */
#define DOWN_LEN 48u
#define UP_LEN 552u
#define IRQ_RX_DONE (1u<<18)
#define IRQ_TX_DONE (1u<<19)

static uint8_t gexp[512], glog[256];
static void gf_init(void)
{
    if(gexp[1]) return;
    unsigned x=1;
    for(int i=0;i<255;i++){ gexp[i]=(uint8_t)x; glog[x]=(uint8_t)i; x<<=1; if(x&0x100)x^=0x187; }
    for(int i=255;i<512;i++) gexp[i]=gexp[i-255];
}
static uint8_t gmul(uint8_t a,uint8_t b){ return (a&&b)?gexp[glog[a]+glog[b]]:0; }
/* All syndromes zero: r(alpha^(120+j)) == 0 for j < roots. */
static bool rs_clean(const uint8_t *r,unsigned n,unsigned roots,unsigned stride)
{
    for(unsigned j=0;j<roots;j++) {
        const uint8_t x=gexp[(120+j)%255];
        uint8_t s=0;
        for(unsigned i=0;i<n;i++) s=gmul(s,x)^r[i*stride];
        if(s) return false;
    }
    return true;
}
/* Systematic encode: out[0..k) = data, out[k..k+roots) = parity. */
static void rs_encode(uint8_t *out,unsigned k,unsigned roots)
{
    uint8_t g[24]={1}; unsigned m=0;           /* descending coefficients */
    for(unsigned j=0;j<roots;j++) {
        const uint8_t r=gexp[(120+j)%255];
        g[m+1]=gmul(r,g[m]);
        for(unsigned i=m;i>=1;i--) g[i]^=gmul(r,g[i-1]);
        m++;
    }
    uint8_t par[24]={0};
    for(unsigned i=0;i<k;i++) {
        const uint8_t fb=out[i]^par[0];
        for(unsigned j=0;j+1<roots;j++) par[j]=par[j+1]^gmul(fb,g[j+1]);
        par[roots-1]=gmul(fb,g[roots]);
    }
    memcpy(out+k,par,roots);
}

static int put(const lr2021_iq_hal *h,uint16_t op,const uint8_t *a,size_t n){ return h->write(h->context,op,a,n); }
/* GFSK packet setup shared by receive and transmit. */
static int gfsk_setup(const lr2021_iq_hal *h,bool up,unsigned len)
{
    const uint8_t type=0x02;
    const uint8_t mod[9]={(uint8_t)(UAT_BPS>>24),(uint8_t)(UAT_BPS>>16),(uint8_t)(UAT_BPS>>8),(uint8_t)UAT_BPS,0,UAT_RXBW,
        (uint8_t)(UAT_DEV>>16),(uint8_t)(UAT_DEV>>8),(uint8_t)UAT_DEV};
    const uint8_t pkt[7]={0,8,0,0,(uint8_t)(len>>8),(uint8_t)len,0};
    const uint64_t sw=up?0x153225B1Dull:0xEACDDA4E2ull;
    uint8_t sync[9]={0};
    for(int i=0;i<5;i++) sync[7-i]=(uint8_t)(sw>>(8*i));
    sync[8]=0x80|36;
    int e=h->standby(h->context);
    if(!e)e=put(h,0x0207,&type,1);
    if(!e)e=put(h,0x0240,mod,9);
    if(!e)e=put(h,0x0241,pkt,7);
    if(!e)e=put(h,0x0244,sync,9);
    return e;
}

typedef struct { unsigned frames, clean, basic, lng, up_blocks_ok, last_counter, counters; } uat_stats;

static void report_down(const uint8_t *f,float rssi,uat_stats *st,uint64_t t_us)
{
    const unsigned type=f[0]>>3;
    const bool lng=type!=0;
    const bool ok=lng?rs_clean(f,48,14,1):rs_clean(f,30,12,1);
    if(!ok) { printf("UAT %8.3f down RS-fail type=%u rssi=%.1f %02X%02X%02X%02X%02X%02X\n",t_us/1e6,type,rssi,f[0],f[1],f[2],f[3],f[4],f[5]); return; }
    st->clean++; if(lng)st->lng++; else st->basic++;
    const unsigned qual=f[0]&7, addr=((unsigned)f[1]<<16)|((unsigned)f[2]<<8)|f[3];
    if(addr==0xAB5E1F) {   /* self-test frame: counter in bytes 20..21 */
        const unsigned c=((unsigned)f[20]<<8)|f[21];
        if(c!=st->last_counter) st->counters++;
        st->last_counter=c;
        printf("UAT %8.3f self frame counter=%u rssi=%.1f\n",t_us/1e6,c,rssi);
        return;
    }
    const uint32_t rawlat=((uint32_t)f[4]<<15)|((uint32_t)f[5]<<7)|(f[6]>>1);
    const uint32_t rawlon=(((uint32_t)f[6]&1)<<23)|((uint32_t)f[7]<<15)|((uint32_t)f[8]<<7)|(f[9]>>1);
    double lat=rawlat*360.0/16777216.0; if(lat>90)lat-=180;
    double lon=rawlon*360.0/16777216.0; if(lon>180)lon-=360;
    const int alt_raw=((int)f[10]<<4)|(f[11]>>4);
    printf("UAT %8.3f down %s type=%u qual=%u addr=%06X lat=%.4f lon=%.4f alt=%d rssi=%.1f\n",
        t_us/1e6,lng?"long":"basic",type,qual,addr,lat,lon,alt_raw?(alt_raw-41)*25:-1,rssi);
}
static void report_up(const uint8_t *f,float rssi,uat_stats *st,uint64_t t_us)
{
    unsigned ok=0;
    for(unsigned b=0;b<6;b++) ok+=rs_clean(f+b,92,20,6);
    st->up_blocks_ok+=ok;
    if(!ok) { printf("UAT %8.3f up RS-fail rssi=%.1f\n",t_us/1e6,rssi); return; }
    st->clean++;
    uint8_t b0[8]; for(int i=0;i<8;i++) b0[i]=f[i*6];
    const uint32_t rawlat=((uint32_t)b0[0]<<15)|((uint32_t)b0[1]<<7)|(b0[2]>>1);
    const uint32_t rawlon=(((uint32_t)b0[2]&1)<<23)|((uint32_t)b0[3]<<15)|((uint32_t)b0[4]<<7)|(b0[5]>>1);
    double lat=rawlat*360.0/16777216.0; if(lat>90)lat-=180;
    double lon=rawlon*360.0/16777216.0; if(lon>180)lon-=360;
    printf("UAT %8.3f up blocks_ok=%u/6 station lat=%.4f lon=%.4f rssi=%.1f\n",t_us/1e6,ok,lat,lon,rssi);
}

/* Self-test transmitter on the other radio. */
typedef struct { int radio; uint32_t hz; volatile bool stop; unsigned sent, failed; int err; SemaphoreHandle_t done; } tx_job;
static void tx_task(void *arg)
{
    tx_job *j=arg;
    const lr2021_iq_hal *h=radio_hal_n(j->radio);
    const lr2021_iq_board *b=radio_board_n(j->radio);
    const uint32_t hz=lr2021_iq_correct_hz(j->hz,b?b->freq_ppb:0);
    const uint8_t freq[4]={(uint8_t)(hz>>24),(uint8_t)(hz>>16),(uint8_t)(hz>>8),(uint8_t)hz};
    const uint8_t pa[3]={0x00,0x12,16}, power[2]={(uint8_t)(int8_t)-18,4};
    const uint8_t all[4]={0xFF,0xFF,0xFF,0xFF}, tmo[3]={0,0x01,0x40}; /* 320 ticks = 10 ms */
    uint8_t f[48];
    h->lock(h->context);
    int e=gfsk_setup(h,false,DOWN_LEN);
    if(!e)e=put(h,0x0200,freq,4);
    if(!e)e=put(h,0x0202,pa,3);
    if(!e)e=put(h,0x0203,power,2);
    for(unsigned c=0;!e && !j->stop;c++) {
        memset(f,0,sizeof(f));
        f[0]=(1u<<3)|0; f[1]=0xAB; f[2]=0x5E; f[3]=0x1F;
        f[20]=(uint8_t)(c>>8); f[21]=(uint8_t)c;
        rs_encode(f,34,14);
        lr2021_iq_dev *d=radio_dev_n(j->radio);
        e=raw_cmd(d,0x011F,NULL,0);
        if(!e)e=raw_cmd(d,0x0116,all,4);
        if(!e)e=raw_fifo(d,true,f,sizeof(f));
        if(!e)e=raw_cmd(d,0x020D,tmo,3);
        uint32_t q=0;
        for(int k=0;!e && k<40 && !(q&IRQ_TX_DONE);k++) {
            uint8_t irq[4]={0};
            esp_rom_delay_us(500);
            e=raw_read(d,0x0117,irq,4);
            q=((uint32_t)irq[0]<<24)|((uint32_t)irq[1]<<16)|((uint32_t)irq[2]<<8)|irq[3];
        }
        if(q&IRQ_TX_DONE) j->sent++; else j->failed++;
        h->unlock(h->context);
        vTaskDelay(pdMS_TO_TICKS(100));
        h->lock(h->context);
    }
    h->standby(h->context);
    h->unlock(h->context);
    j->err=e;
    xSemaphoreGive(j->done);
    vTaskDelete(NULL);
}

int uat_command(int argc,char **argv)
{
    unsigned secs=10, boost=7; int radio=radio_count()>1?1:0; bool up=false, self=false;
    uint32_t hz=UAT_HZ;
    for(int i=1;i<argc;i++) {
        if(!strcmp(argv[i],"up")) up=true;
        else if(!strcmp(argv[i],"down")) up=false;
        else if(!strcmp(argv[i],"a")) radio=0;
        else if(!strcmp(argv[i],"b")) radio=1;
        else if(!strcmp(argv[i],"self")) self=true;
        else if(argv[i][0]=='g') boost=(unsigned)atoi(argv[i]+1)&7;
        else if(argv[i][0]=='f') hz=(uint32_t)(atof(argv[i]+1)*1e6+0.5);
        else secs=(unsigned)atoi(argv[i]);
    }
    if(!secs || secs>600) { puts("usage: uat [1..600 s] [down|up] [a|b] [g0..g7] [fMHz] [self]"); return 1; }
    if(self && (hz<902000000u || hz>928000000u || up || radio_count()<2)) {
        puts("uat: self test needs two radios, downlink, and a 902..928 MHz frequency"); return 1;
    }
    if(!radio_ready_n(radio) || (self && !radio_ready_n(!radio))) { puts("uat: radio not ready"); return 1; }
    gf_init();
    lr2021_iq_rx rx=radio_dev_n(radio)->rx;
    const lr2021_iq_rx saved=rx;
    lr2021_iq_rx other_saved=radio_dev_n(!radio)->rx;
    rx.frequency_hz=hz; rx.gain_step=0; rx.boost=(uint8_t)boost;
    uint16_t errs=0;
    int e=radio_apply_n(radio,&rx,&errs);
    if(e) { printf("uat: receive setup at %lu Hz failed %d errors=%04X\n",(unsigned long)hz,e,errs); return 1; }
    const lr2021_iq_hal *h=radio_hal_n(radio);
    lr2021_iq_dev *dv=radio_dev_n(radio);
    const unsigned len=up?UP_LEN:DOWN_LEN;
    uint8_t *buf=malloc(UP_LEN+64);
    if(!buf) { puts("uat: no memory"); return 1; }
    h->lock(h->context);
    const uint8_t all[4]={0xFF,0xFF,0xFF,0xFF}, cont[3]={0xFF,0xFF,0xFF};
    e=gfsk_setup(h,up,len);
    if(!e)e=put(h,0x0116,all,4);
    if(!e)e=put(h,0x011E,NULL,0);
    if(!e)e=raw_cmd(dv,0x020C,cont,3);
    printf("uat: radio %c %s %.3f MHz %u s boost %u setup=%d%s\n",'A'+radio,up?"uplink":"downlink",
        hz/1e6,secs,boost,e,self?" (self test: other radio sends)":"");
    static tx_job job;
    if(!e && self) {
        memset(&job,0,sizeof(job)); job.radio=!radio; job.hz=hz; job.done=xSemaphoreCreateBinary();
        if(!job.done || xTaskCreatePinnedToCore(tx_task,"uat_tx",4096,&job,configMAX_PRIORITIES-3,NULL,0)!=pdPASS) {
            puts("uat: transmitter task failed"); self=false;
        }
    }
    uat_stats st={0};
    size_t have=0;
    float rmin=0, rmax=-200; double rsum=0; unsigned rn=0;
    const uint64_t t0=esp_timer_get_time(), end=t0+(uint64_t)secs*1000000u;
    uint64_t next_print=t0+5000000u;
    while(!e && esp_timer_get_time()<end) {
        uint8_t lv[2]={0}, irq[4]={0}, rs[2]={0};
        if(!raw_read(dv,0x020B,rs,2)) {
            const float d=-(float)((((unsigned)rs[0])<<1)|(rs[1]&1u))/2.0f;
            if(!rn || d<rmin) rmin=d;
            if(d>rmax) rmax=d;
            rsum+=d; rn++;
        }
        e=raw_read(dv,0x011C,lv,2);
        unsigned level=((unsigned)lv[0]<<8)|lv[1];
        if(!e && level) {
            if(level>UP_LEN+64-have) level=UP_LEN+64-have;
            if(level) { e=raw_fifo(dv,false,buf+have,level); have+=level; }
        }
        if(!e) e=raw_read(dv,0x0117,irq,4);
        const uint32_t q=((uint32_t)irq[0]<<24)|((uint32_t)irq[1]<<16)|((uint32_t)irq[2]<<8)|irq[3];
        if(!e && (q&IRQ_RX_DONE)) {
            e=raw_read(dv,0x011C,lv,2);
            level=((unsigned)lv[0]<<8)|lv[1];
            if(!e && level) {
                if(level>UP_LEN+64-have) level=UP_LEN+64-have;
                if(level) { e=raw_fifo(dv,false,buf+have,level); have+=level; }
            }
            uint8_t ps[6]={0};
            if(!e) e=raw_read(dv,0x0247,ps,6);
            const float rssi=-(float)(((unsigned)ps[3]<<1)|(ps[4]&1u))/2.0f;
            st.frames++;
            if(have>=len) { if(up) report_up(buf,rssi,&st,esp_timer_get_time()-t0); else report_down(buf,rssi,&st,esp_timer_get_time()-t0); }
            else printf("uat: short frame %u bytes\n",(unsigned)have);
            have=0;
            if(!e)e=raw_cmd(dv,0x0116,all,4);
            if(!e)e=raw_cmd(dv,0x011E,NULL,0);
            if(!e)e=raw_cmd(dv,0x020C,cont,3);
        }
        if(esp_timer_get_time()>=next_print) {
            next_print+=5000000u;
            printf("uat: %u s frames=%u clean=%u rssi min/avg/max %.1f/%.1f/%.1f\n",(unsigned)((esp_timer_get_time()-t0)/1000000u),
                st.frames,st.clean,rmin,rn?rsum/rn:0.0,rmax);
            rmin=0; rmax=-200; rsum=0; rn=0;
        }
        vTaskDelay(1);
    }
    uint8_t rs[14]={0};
    raw_read(dv,0x0246,rs,14);
    h->unlock(h->context);
    if(self) { job.stop=true; xSemaphoreTake(job.done,portMAX_DELAY); vSemaphoreDelete(job.done);
        printf("uat: self sender sent=%u failed=%u err=%d\n",job.sent,job.failed,job.err);
        radio_apply_n(!radio,&other_saved,NULL); }
    free(buf);
    printf("uat: done err=%d frames=%u clean=%u basic=%u long=%u up_blocks_ok=%u self_counters=%u chip: rx=%u crc=%u len_err=%u pre=%u sync_ok=%u sync_fail=%u tmo=%u\n",
        e,st.frames,st.clean,st.basic,st.lng,st.up_blocks_ok,st.counters,
        (rs[0]<<8)|rs[1],(rs[2]<<8)|rs[3],(rs[4]<<8)|rs[5],(rs[6]<<8)|rs[7],(rs[8]<<8)|rs[9],(rs[10]<<8)|rs[11],(rs[12]<<8)|rs[13]);
    const int r=radio_apply_n(radio,&saved,NULL);
    if(r) printf("uat: restoring the receive setup failed %d\n",r);
    return e?1:0;
}
