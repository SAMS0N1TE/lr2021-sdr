/* `xpond <rx MHz> [shift Hz] [seconds] [pPOWER]`: a live linear transponder.
 * Radio A receives 125000 pairs/s (LoRa source 2, BW 31.25 kHz route) at f1;
 * radio B re-radiates the same complex baseband at f2 = f1 + shift through
 * the ROM 1.24 I/Q playback path (command 0x0293), fed from a ring buffer
 * while A is still receiving. The ROM counts at most 32767 pairs per run, so
 * B chains 262 ms segments and the gap between them is measured.
 *
 * Built-in check: 50 ms after B starts, a 20 ms tone at -shift is added to
 * B's output. It lands on f1, A hears it, B re-sends it at f1 + shift, A hears
 * that, and so on: a staircase stepping by `shift` once per round trip. A
 * measures power at five steps (1 ms blocks) and prints the onset of each, so
 * the round-trip latency is read off the air with no other hardware.
 *
 * Gain: A's samples are scaled to radius 48 by a fast peak follower, but never
 * by more than 48 / (10 x the noise RMS measured before B starts), so idle
 * noise is not re-radiated at full scale. ISM frequencies only, -9 dBm default. */
#include "radio.h"
#include "rawlr.h"
#include <math.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

#define RATE 125000u
#define RING_PAIRS 32768u
#define TARGET_PAIRS 2048u        /* 16 ms of buffer before B starts */
#define SEG_PAIRS 32766u
#define BINS 5
#define BLOCKS 800                /* 1 ms analysis blocks recorded */
#define TX_FIFO 1024u
#define TX_PREFILL 896u
#define TX_REFILL_AT 768u

static int8_t *ring;
static volatile uint32_t wr, rd;
static volatile bool armed, stop, tx_started;
static volatile unsigned overflow, underrun, dropped;
static float noise_acc; static unsigned noise_n; static float gmax=0, env=0;
static int shift_hz; static float cap_factor=10.0f;
static float bin_hz[BINS];
static float *table;              /* BLOCKS x BINS dB */
static unsigned blocks_done;
static uint64_t tx_start_block;   /* block index when B started */
static float acc_re[BINS], acc_im[BINS], ph_re[BINS], ph_im[BINS], rot_re[BINS], rot_im[BINS];
static unsigned acc_n;
static uint64_t pairs_seen;

static bool rx_sink(void *ctx,const uint8_t *data,size_t n,uint64_t first)
{
    (void)ctx; (void)first;
    const int16_t *w=(const int16_t *)data;
    const size_t pairs=n/4;
    float blockpeak=0;
    for(size_t k=0;k<pairs;k++) {
        const float i=w[2*k], q=w[2*k+1];
        const float m2=i*i+q*q;
        if(!armed) { noise_acc+=m2; noise_n++; }
        if(m2>blockpeak) blockpeak=m2;
        /* analysis */
        for(int b=0;b<BINS;b++) {
            acc_re[b]+=i*ph_re[b]+q*ph_im[b];
            acc_im[b]+=q*ph_re[b]-i*ph_im[b];
            const float r=ph_re[b]*rot_re[b]-ph_im[b]*rot_im[b];
            ph_im[b]=ph_re[b]*rot_im[b]+ph_im[b]*rot_re[b]; ph_re[b]=r;
        }
        if(++acc_n==RATE/1000) {
            if(blocks_done<BLOCKS) for(int b=0;b<BINS;b++) {
                const float p=(acc_re[b]*acc_re[b]+acc_im[b]*acc_im[b])/(acc_n*(float)acc_n);
                table[blocks_done*BINS+b]=10.0f*log10f(p+1e-3f);
            }
            for(int b=0;b<BINS;b++) { acc_re[b]=acc_im[b]=0;
                const float m=sqrtf(ph_re[b]*ph_re[b]+ph_im[b]*ph_im[b]); ph_re[b]/=m; ph_im[b]/=m; }
            acc_n=0; blocks_done++;
        }
        /* gain and ring */
        if(armed) {
            float g=env>0?48.0f/env:0; if(g>gmax) g=gmax;
            float oi=i*g, oq=q*g, r2=oi*oi+oq*oq;
            if(r2>56.0f*56.0f) { const float s=56.0f/sqrtf(r2); oi*=s; oq*=s; }
            if(wr-rd<RING_PAIRS) { const uint32_t at=(wr%RING_PAIRS)*2; ring[at]=(int8_t)lrintf(oi); ring[at+1]=(int8_t)lrintf(oq); wr++; }
            else overflow++;
        }
    }
    pairs_seen+=pairs;
    const float pk=sqrtf(blockpeak);
    env = pk>env ? pk : env*0.995f;
    if(!armed && pairs_seen>=RATE/10) {   /* 100 ms of noise */
        const float rms=sqrtf(noise_acc/(noise_n?noise_n:1));
        gmax=48.0f/(cap_factor*(rms>1?rms:1));
        armed=true;
    }
    return !stop;
}

typedef struct { int radio; uint32_t hz; int power; unsigned secs; int err; unsigned segments; uint64_t max_gap_us, sum_gap_us; unsigned min_level; SemaphoreHandle_t done; } tx_job;
static unsigned ping_left, ping_pos;
static void pull(uint8_t *dst,size_t bytes)
{
    int8_t *o=(int8_t *)dst;
    if(wr-rd>TARGET_PAIRS+4096u) { dropped+=wr-rd-TARGET_PAIRS; rd=wr-TARGET_PAIRS; }
    for(size_t k=0;k<bytes/2;k++) {
        int i=0,q=0;
        if(wr!=rd) { const uint32_t at=(rd%RING_PAIRS)*2; i=ring[at]; q=ring[at+1]; rd++; }
        else underrun++;
        if(ping_left) {
            const float a=6.2831853f*(float)(-shift_hz)*ping_pos/RATE;
            i+=(int)lrintf(40.0f*cosf(a)); q+=(int)lrintf(40.0f*sinf(a));
            ping_pos++; ping_left--;
            i=i>56?56:i<-56?-56:i;
            q=q>56?56:q<-56?-56:q;
        }
        o[2*k]=(int8_t)i; o[2*k+1]=(int8_t)q;
    }
}
static int put(const lr2021_iq_hal *h,uint16_t op,const uint8_t *a,size_t n){ return h->write(h->context,op,a,n); }
/* The playback setup of lr2021_iq_tx.c, one segment of n pairs. */
static int seg_setup(const lr2021_iq_hal *h,lr2021_iq_dev *d,uint32_t hz,int power,unsigned n)
{
    const uint8_t type=0x0A;
    const uint8_t freq[4]={(uint8_t)(hz>>24),(uint8_t)(hz>>16),(uint8_t)(hz>>8),(uint8_t)hz};
    const uint8_t mod[7]={(uint8_t)(RATE>>24),(uint8_t)(RATE>>16),(uint8_t)(RATE>>8),(uint8_t)RATE,0,226,0};
    const unsigned bytes=2*n;
    const uint8_t pkt[6]={0,32,0,(uint8_t)(bytes>>8),(uint8_t)bytes,0};
    const uint8_t sync[5]={0,0,0,0,0};
    const uint8_t pa[3]={0x00,0x12,16};
    const uint8_t pw[2]={(uint8_t)(int8_t)power,4}, fallback=1;
    const uint8_t cmd[7]={(uint8_t)(n>>8),(uint8_t)n,(uint8_t)(RATE>>24),(uint8_t)(RATE>>16),(uint8_t)(RATE>>8),(uint8_t)RATE,0};
    const uint8_t all[4]={0xFF,0xFF,0xFF,0xFF}, stby=0;
    int e=raw_cmd(d,0x0128,&stby,1);
    if(!e)e=raw_cmd(d,0x0116,all,4);
    if(!e)e=put(h,0x0111,NULL,0);
    if(!e)e=put(h,0x0207,&type,1);
    if(!e)e=put(h,0x0200,freq,4);
    if(!e)e=put(h,0x0281,mod,7);
    if(!e)e=put(h,0x0282,pkt,6);
    if(!e)e=put(h,0x0284,sync,5);
    if(!e)e=put(h,0x0202,pa,3);
    if(!e)e=put(h,0x0203,pw,2);
    if(!e)e=put(h,0x0206,&fallback,1);
    if(!e)e=h->write32(h->context,0xF3002C,0x804000);
    if(!e)e=h->write32(h->context,0xF30034,0x3FC);
    if(!e)e=put(h,0x0293,cmd,7);
    return e;
}
static void tx_task(void *arg)
{
    tx_job *j=arg;
    const lr2021_iq_hal *h=radio_hal_n(j->radio);
    lr2021_iq_dev *d=radio_dev_n(j->radio);
    const lr2021_iq_board *bd=radio_board_n(j->radio);
    const uint32_t hz=lr2021_iq_correct_hz(j->hz,bd?bd->freq_ppb:0);
    static uint8_t chunk[1020];
    while(!stop && (!armed || wr-rd<TARGET_PAIRS)) vTaskDelay(1);
    h->lock(h->context);
    int e=0;
    j->min_level=TX_FIFO;
    uint64_t seg_end=0;
    const uint64_t t_end=esp_timer_get_time()+(uint64_t)j->secs*1000000u;
    bool first=true;
    while(!e && !stop && esp_timer_get_time()<t_end) {
        e=seg_setup(h,d,hz,j->power,SEG_PAIRS);
        const uint8_t clr[2]={0x3F,0x3F}, all[4]={0xFF,0xFF,0xFF,0xFF};
        if(!e)e=raw_cmd(d,0x011F,NULL,0);
        if(!e)e=raw_cmd(d,0x0116,all,4);
        if(!e)e=raw_cmd(d,0x0114,clr,2);
        const size_t total=2u*SEG_PAIRS; size_t queued=0;
        if(!e) { pull(chunk,TX_PREFILL); e=raw_fifo(d,true,chunk,TX_PREFILL); queued=TX_PREFILL; }
        const uint32_t ticks=(uint32_t)(((uint64_t)SEG_PAIRS*1000000u/RATE+50000)*32/1000);
        const uint8_t tm[3]={(uint8_t)(ticks>>16),(uint8_t)(ticks>>8),(uint8_t)ticks};
        if(!e)e=raw_cmd(d,0x020D,tm,3);
        const uint64_t now=esp_timer_get_time();
        if(first) { tx_start_block=blocks_done; ping_pos=0; first=false; tx_started=true; }
        else { const uint64_t gap=now-seg_end; j->sum_gap_us+=gap; if(gap>j->max_gap_us) j->max_gap_us=gap; }
        uint32_t q=0;
        while(!e && !(q&((1u<<19)|(1u<<21)))) {
            if(j->segments==0 && blocks_done>=tx_start_block+50 && !ping_pos && !ping_left) ping_left=RATE/50;
            uint8_t lv[2]={0};
            if(queued<total) {
                e=raw_read(d,0x011D,lv,2);
                const unsigned fill=((unsigned)lv[0]<<8)|lv[1];
                if(!e && fill<j->min_level) j->min_level=fill;
                if(!e && fill<=TX_REFILL_AT) {
                    size_t nb=(TX_PREFILL-fill)&~1u; if(nb>total-queued) nb=total-queued;
                    if(nb) { pull(chunk,nb); e=raw_fifo(d,true,chunk,nb); queued+=nb; }
                }
            }
            uint8_t irq[4]={0};
            if(!e) e=raw_read(d,0x0117,irq,4);
            q=((uint32_t)irq[0]<<24)|((uint32_t)irq[1]<<16)|((uint32_t)irq[2]<<8)|irq[3];
            if(!(q&(1u<<19))) esp_rom_delay_us(300);
        }
        seg_end=esp_timer_get_time();
        j->segments++;
        if(q&(1u<<21)) { e=LR2021_IQ_TIMEOUT; break; }
    }
    const uint8_t stby=0;
    raw_cmd(d,0x0128,&stby,1);
    h->unlock(h->context);
    j->err=e;
    xSemaphoreGive(j->done);
    vTaskDelete(NULL);
}
typedef struct { int radio; unsigned ms; int err; lr2021_iq_result res; SemaphoreHandle_t done; } rx_job;
static void rx_task(void *arg)
{
    rx_job *j=arg;
    j->err=lr2021_iq_stream_checked_fifo(radio_hal_n(j->radio),j->ms,1024,rx_sink,NULL,&j->res);
    stop=true;
    xSemaphoreGive(j->done);
    vTaskDelete(NULL);
}
static bool ism(uint32_t hz){ return (hz>=902000000u && hz<=928000000u) || (hz>=433050000u && hz<=434790000u); }

int xpond_command(int argc,char **argv)
{
    if(argc<2) { puts("usage: xpond <rx MHz> [shift Hz, default -5000] [1..60 s] [pPOWER half-dB, default -18]"); return 1; }
    const uint32_t f1=(uint32_t)(atof(argv[1])*1e6+0.5);
    shift_hz=argc>2?atoi(argv[2]):-5000;
    unsigned secs=argc>3?(unsigned)atoi(argv[3]):10;
    int power=-18;
    cap_factor=10.0f;
    for(int i=2;i<argc;i++) { if(argv[i][0]=='p') power=atoi(argv[i]+1); if(argv[i][0]=='c') cap_factor=(float)atof(argv[i]+1); }
    const uint32_t f2=(uint32_t)((int64_t)f1+shift_hz);
    if(!secs || secs>60 || !ism(f2) || power>-6 || power<-19 || shift_hz==0 || abs(shift_hz)>30000) {
        puts("xpond: f1+shift must be ISM (902-928, 433.05-434.79 MHz), shift 1..30000 Hz either way, power -19..-6, 1..60 s"); return 1;
    }
    if(radio_count()<2 || !radio_ready_n(0) || !radio_ready_n(1)) { puts("xpond: both radios must be ready"); return 1; }
    if(!ring) ring=heap_caps_malloc(RING_PAIRS*2,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(!ring) ring=malloc(RING_PAIRS*2);
    if(!table) table=heap_caps_malloc(BLOCKS*BINS*sizeof(float),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(!table) table=malloc(BLOCKS*BINS*sizeof(float));
    if(!ring || !table) { printf("xpond: no memory (ring %p table %p, free %u, largest %u)\n",ring,table,
        (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT),(unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT)); return 1; }
    memset(table,0,BLOCKS*BINS*sizeof(float));
    wr=rd=0; armed=stop=tx_started=false; overflow=underrun=dropped=0; noise_acc=0; noise_n=0; gmax=env=0;
    blocks_done=0; acc_n=0; pairs_seen=0; ping_left=0; ping_pos=0; tx_start_block=0;
    for(int b=0;b<BINS;b++) {
        bin_hz[b]=(float)(-shift_hz)+(float)b*shift_hz;     /* ping, f1, f1+s, f1+2s, f1+3s */
        ph_re[b]=1; ph_im[b]=0; acc_re[b]=acc_im[b]=0;
        const float a=6.2831853f*bin_hz[b]/RATE; rot_re[b]=cosf(a); rot_im[b]=sinf(a);
    }
    const lr2021_iq_rx saved_a=radio_dev_n(0)->rx, saved_b=radio_dev_n(1)->rx;
    lr2021_iq_rx rx=saved_a;
    rx.frequency_hz=f1; rx.bandwidth_hz=31250; rx.route=LR2021_IQ_ROUTE_SOURCE2; rx.gain_step=0;
    uint16_t errs=0;
    int e=radio_apply_n(0,&rx,&errs);
    if(e) { printf("xpond: A setup failed %d errors=%04X\n",e,errs); return 1; }
    printf("xpond: A hears %.6f MHz, B sends %.6f MHz (shift %+d Hz), %u s, power %d half-dB\n",f1/1e6,f2/1e6,shift_hz,secs,power);
    static rx_job rj; static tx_job tj;
    memset(&rj,0,sizeof(rj)); memset(&tj,0,sizeof(tj));
    rj.radio=0; rj.ms=secs*1000u+300u; rj.done=xSemaphoreCreateBinary();
    tj.radio=1; tj.hz=f2; tj.power=power; tj.secs=secs; tj.done=xSemaphoreCreateBinary();
    if(!rj.done || !tj.done) { puts("xpond: no memory"); return 1; }
    xTaskCreatePinnedToCore(rx_task,"xp_rx",6144,&rj,configMAX_PRIORITIES-2,NULL,1);
    xTaskCreatePinnedToCore(tx_task,"xp_tx",6144,&tj,configMAX_PRIORITIES-2,NULL,0);
    xSemaphoreTake(tj.done,portMAX_DELAY);
    stop=true;
    xSemaphoreTake(rj.done,portMAX_DELAY);
    vSemaphoreDelete(tj.done); vSemaphoreDelete(rj.done);
    printf("xpond: rx err=%d recovery=%d validated=%u | tx err=%d segments=%u gap avg/max us %" PRIu64 "/%" PRIu64
        " fifo_min=%u | ring overflow=%u underrun=%u dropped=%u gmax=%.4f\n",
        rj.err,rj.res.recovery_error,(unsigned)rj.res.validated_bytes,tj.err,tj.segments,
        tj.segments>1?tj.sum_gap_us/(tj.segments-1):0,tj.max_gap_us,tj.min_level,overflow,underrun,dropped,gmax);
    /* Staircase from the ping (block t0+50): base = mean of blocks t0+20..t0+45,
       onset = first block from t0+48 that is 12 dB over base. */
    const unsigned t0=(unsigned)tx_start_block, nb=blocks_done<BLOCKS?blocks_done:BLOCKS;
    float base[BINS];
    for(int b=0;b<BINS;b++) {
        float s=0; unsigned cnt=0;
        for(unsigned k=t0+20;k<t0+46 && k<nb;k++) { s+=table[k*BINS+b]; cnt++; }
        base[b]=cnt?s/cnt:0;
        int onset=-1; float peak=-200;
        for(unsigned k=t0+48;k<nb && k<t0+400;k++) { const float v=table[k*BINS+b]; if(v>peak) peak=v; if(onset<0 && v>base[b]+12) onset=(int)k-(int)(t0+50); }
        printf("xpond: bin %+6.0f Hz base %.1f dB peak %.1f dB onset %d ms after the ping\n",bin_hz[b],base[b],peak,onset);
    }
    puts("xpond: ms from ping, dB over base per bin: ping f1 +1 +2 +3");
    for(unsigned r=0;r<50 && t0+48+r*2<nb;r++) {
        printf("xpond: %4d",(int)r*2-2);
        for(int b=0;b<BINS;b++) {
            float m=-200; for(unsigned k=t0+48+r*2;k<t0+50+r*2 && k<nb;k++) if(table[k*BINS+b]>m) m=table[k*BINS+b];
            printf(" %5.1f",m-base[b]);
        }
        puts("");
    }    radio_apply_n(0,&saved_a,NULL);
    radio_apply_n(1,&saved_b,NULL);
    return (rj.err||tj.err)?1:0;
}
