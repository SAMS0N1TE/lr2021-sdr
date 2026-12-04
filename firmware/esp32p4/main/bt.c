/* Classic Bluetooth LAP hunter on LR2021s.
 *
 * `btraw <ch|MHz> [a|b] [s] [syncN] [preN] [lenN]`: one radio, GFSK 1 Mbps raw
 * bitstream at 2402 + ch MHz, byte rate and LAP hits; the knobs are for
 * finding the chip's raw-stream setup.
 * `bthunt [secs] [chA] [chB] [hop S]`: both radios at once, each on its own
 * BR channel (optionally hopping to new channels every S seconds), each
 * streaming raw bits into its own core's searcher.
 *
 * Every BR/EDR packet starts with a 72-bit access code: 4-bit preamble, a
 * 64-bit sync word, 4-bit trailer. The sync word carries the piconet master's
 * LAP in clear (air bits 34..57) plus a 6-bit Barker tail, and 34 BCH(64,30)
 * parity bits, all scrambled with the PN sequence 0x83848D96BBCC54FC (BT Core
 * Vol 2 Part B 6.3.3.1). The word is affine in the LAP, so the expected sync
 * for any 64-bit window is three table lookups away: a window that matches
 * within one bit error is a real access code, and its LAP names the piconet
 * (headphones, a car kit, a phone paging). GIAC 0x9E8B33 marks inquiry. */
#include "radio.h"
#include "rawlr.h"
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_timer.h"
#include "esp_rom_sys.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

#define BT_BPS 1000000u
#define BT_DEV 160000u
#define BT_RXBW 8          /* 1538 kHz */
#define IRQ_RX_DONE (1u<<18)
static const uint64_t BT_PN=0x83848D96BBCC54FCull, BT_G=0x585713DA9ull;
static uint64_t bt_base, bt_t[3][256];

static uint64_t bt_gen_raw(uint32_t lap)
{
    const uint64_t barker=(lap>>23)&1u ? 0x13u : 0x2Cu;
    const uint64_t info=(uint64_t)(lap&0xFFFFFFu)|(barker<<24);
    const uint64_t xt=info^(BT_PN>>34);
    uint64_t v=xt<<34;
    for(int k=63;k>=34;k--) if((v>>k)&1u) v^=BT_G<<(k-34);
    return ((v&((1ull<<34)-1))|(xt<<34))^BT_PN;
}
static void bt_tables(void)
{
    if(bt_base) return;
    bt_base=bt_gen_raw(0);
    uint64_t m[24];
    for(int i=0;i<24;i++) m[i]=bt_gen_raw(1u<<i)^bt_base;
    for(int b=0;b<3;b++) for(int v=0;v<256;v++) {
        uint64_t x=0; for(int j=0;j<8;j++) if(v&(1<<j)) x^=m[8*b+j];
        bt_t[b][v]=x;
    }
}
static inline uint64_t bt_sync(uint32_t lap) { return bt_base^bt_t[0][lap&255u]^bt_t[1][(lap>>8)&255u]^bt_t[2][(lap>>16)&255u]; }

typedef struct { uint32_t lap; unsigned n[2]; unsigned errs; uint8_t ch[2]; float rssi; uint32_t first_ms, last_ms; } bt_lap;
#define BT_MAXLAPS 48
static bt_lap bt_laps[BT_MAXLAPS]; static int bt_nlaps; static unsigned bt_hits;
static portMUX_TYPE bt_mux=portMUX_INITIALIZER_UNLOCKED;
static int64_t bt_t0;

static void bt_hit(int radio,uint32_t lap,int errs,int ch,float rssi)
{
    const uint32_t now=(uint32_t)((esp_timer_get_time()-bt_t0)/1000);
    taskENTER_CRITICAL(&bt_mux);
    bt_hits++;
    int i=0; while(i<bt_nlaps && bt_laps[i].lap!=lap) i++;
    if(i==bt_nlaps && bt_nlaps<BT_MAXLAPS) { memset(&bt_laps[i],0,sizeof(bt_laps[i])); bt_laps[i].lap=lap; bt_laps[i].first_ms=now; bt_nlaps++; }
    if(i<bt_nlaps) {
        bt_lap *l=&bt_laps[i];
        l->n[radio&1]++; l->errs+=(unsigned)errs; l->ch[radio&1]=(uint8_t)ch; l->rssi=rssi; l->last_ms=now;
    }
    taskEXIT_CRITICAL(&bt_mux);
}
typedef struct { uint64_t w; unsigned nbits; } bt_sr;
static unsigned bt_feed(bt_sr *s,const uint8_t *d,size_t n,int radio,int ch,float rssi)
{
    unsigned found=0;
    uint64_t w=s->w; unsigned nb=s->nbits;
    for(size_t i=0;i<n;i++) {
        const unsigned byte=d[i];
        for(int b=7;b>=0;b--) {
            w=(w>>1)|((uint64_t)((byte>>b)&1u)<<63);
            if(nb<64) { nb++; continue; }
            const uint32_t lap=(uint32_t)(w>>34)&0xFFFFFFu;
            const int e=__builtin_popcountll(bt_sync(lap)^w);
            if(e<=1) { bt_hit(radio,lap,e,ch,rssi); found++; }
        }
    }
    s->w=w; s->nbits=nb;
    return found;
}

typedef struct { int synclen, pre, len; } bt_cfg;
static int bt_setup(int radio,uint32_t hz,const bt_cfg *c)
{
    lr2021_iq_rx rx=radio_dev_n(radio)->rx;
    rx.frequency_hz=hz; rx.gain_step=0; rx.boost=7;
    uint16_t errs=0;
    int e=radio_apply_n(radio,&rx,&errs);
    if(e) return e;
    const lr2021_iq_hal *h=radio_hal_n(radio); lr2021_iq_dev *d=radio_dev_n(radio);
    const uint8_t type=0x02, stby=1, all[4]={0xFF,0xFF,0xFF,0xFF}, cont[3]={0xFF,0xFF,0xFF};
    const uint8_t mod[9]={(uint8_t)(BT_BPS>>24),(uint8_t)(BT_BPS>>16),(uint8_t)(BT_BPS>>8),(uint8_t)BT_BPS,0,BT_RXBW,
        (uint8_t)(BT_DEV>>16),(uint8_t)(BT_DEV>>8),(uint8_t)BT_DEV};
    const uint8_t pkt[7]={0,8,(uint8_t)c->pre,0,(uint8_t)(c->len>>8),(uint8_t)c->len,0};
    uint8_t sync[9]={0,0,0,0,0,0,0x55,0x55,(uint8_t)(0x80|c->synclen)};
    if(c->synclen<0) sync[8]=0;
    h->lock(h->context);
    e=raw_cmd(d,0x0128,&stby,1);
    if(!e)e=h->write(h->context,0x0207,&type,1);
    if(!e)e=h->write(h->context,0x0240,mod,9);
    if(!e)e=h->write(h->context,0x0241,pkt,7);
    if(!e)e=h->write(h->context,0x0244,sync,9);
    if(!e)e=raw_cmd(d,0x0116,all,4);
    if(!e)e=raw_cmd(d,0x011E,NULL,0);
    if(!e)e=raw_cmd(d,0x020C,cont,3);
    h->unlock(h->context);
    return e;
}
/* Drains the FIFO for up to ms; restarts RX after each fixed-length frame. */
typedef struct { unsigned bytes, frames, hits; int err; float rssi; } bt_run;
static void bt_stream(int radio,int ch,const bt_cfg *c,unsigned ms,bt_sr *sr,bt_run *r,volatile bool *stop,uint8_t *dump,size_t dumpn)
{
    lr2021_iq_dev *d=radio_dev_n(radio); const lr2021_iq_hal *h=radio_hal_n(radio);
    const uint8_t all[4]={0xFF,0xFF,0xFF,0xFF}, cont[3]={0xFF,0xFF,0xFF};
    static uint8_t buf[2][1024];
    uint8_t *b=buf[radio&1];
    const int64_t end=esp_timer_get_time()+(int64_t)ms*1000;
    unsigned spin=0;
    while(!r->err && esp_timer_get_time()<end && !(stop && *stop)) {
        uint8_t lv[2]={0}, irq[4]={0}, rs[2]={0};
        h->lock(h->context);
        int e=raw_read(d,0x011C,lv,2);
        unsigned level=((unsigned)lv[0]<<8)|lv[1];
        if(level>1020) level=1020;
        if(!e && level) e=raw_fifo(d,false,b,level);
        if(!e && (++spin&15)==0 && !raw_read(d,0x020B,rs,2)) r->rssi=-(float)((((unsigned)rs[0])<<1)|(rs[1]&1u))/2.0f;
        if(!e) e=raw_read(d,0x0117,irq,4);
        const uint32_t q=((uint32_t)irq[0]<<24)|((uint32_t)irq[1]<<16)|((uint32_t)irq[2]<<8)|irq[3];
        if(!e && (q&IRQ_RX_DONE)) {
            r->frames++;
            e=raw_cmd(d,0x0116,all,4);
            if(!e) e=raw_cmd(d,0x020C,cont,3);
        }
        h->unlock(h->context);
        if(e) { r->err=e; break; }
        if(level) {
            if(dump && r->bytes<dumpn) memcpy(dump+r->bytes,b,level+r->bytes>dumpn?dumpn-r->bytes:level);
            r->bytes+=level;
            r->hits+=bt_feed(sr,b,level,radio,ch,r->rssi);
        }
        if(level<256) vTaskDelay(1);
    }
}
static uint32_t bt_hz(int ch) { return 2402000000u+(uint32_t)ch*1000000u; }

int btraw_command(int argc,char **argv)
{
    if(argc<2) { puts("usage: btraw <ch 0..78 | MHz> [a|b] [secs] [syncN|sync-] [preN] [lenN]"); return 1; }
    double f=atof(argv[1]); int ch=f>=2400?(int)(f-2402+0.5):(int)f;
    int radio=0; unsigned secs=2; bt_cfg c={.synclen=0,.pre=8,.len=4000};   /* sync 0 + 8-bit preamble detector = raw stream */
    for(int i=2;i<argc;i++) {
        if(!strcmp(argv[i],"a")) radio=0; else if(!strcmp(argv[i],"b")) radio=1;
        else if(!strcmp(argv[i],"sync-")) c.synclen=-1;
        else if(!strncmp(argv[i],"sync",4)) c.synclen=atoi(argv[i]+4);
        else if(!strncmp(argv[i],"pre",3)) c.pre=atoi(argv[i]+3);
        else if(!strncmp(argv[i],"len",3)) c.len=atoi(argv[i]+3);
        else if(atoi(argv[i])>0) secs=(unsigned)atoi(argv[i]);
    }
    if(ch<0 || ch>78 || !radio_ready_n(radio)) { puts("btraw: bad channel or radio not ready"); return 1; }
    bt_tables();
    const lr2021_iq_rx saved=radio_dev_n(radio)->rx;
    bt_nlaps=0; bt_hits=0; bt_t0=esp_timer_get_time();
    int e=bt_setup(radio,bt_hz(ch),&c);
    printf("btraw: radio %c ch %d (%.0f MHz) sync %d pre %d len %d setup=%d giac_sync=%016" PRIx64 "\n",'A'+radio,ch,bt_hz(ch)/1e6,c.synclen,c.pre,c.len,e,bt_sync(0x9E8B33));
    if(e) { radio_apply_n(radio,&saved,NULL); return 1; }
    static uint8_t dump[64];
    bt_sr sr={0}; bt_run r={0};
    const int64_t t0=esp_timer_get_time();
    bt_stream(radio,ch,&c,secs*1000u,&sr,&r,NULL,dump,sizeof(dump));
    const double dt=(esp_timer_get_time()-t0)/1e6;
    printf("btraw: %u bytes in %.2f s (%.0f kbit/s), %u frames, %u LAP hits, rssi %.1f, err %d\n",r.bytes,dt,r.bytes*8/dt/1000,r.frames,r.hits,r.rssi,r.err);
    printf("btraw: first bytes"); for(unsigned i=0;i<sizeof(dump) && i<r.bytes;i++) printf(" %02X",dump[i]); putchar('\n');
    for(int i=0;i<bt_nlaps;i++) printf("  LAP %06" PRIX32 " x%u%s\n",bt_laps[i].lap,bt_laps[i].n[0]+bt_laps[i].n[1],bt_laps[i].lap==0x9E8B33?" (GIAC inquiry)":"");
    radio_hal_n(radio)->standby(radio_hal_n(radio)->context);
    radio_apply_n(radio,&saved,NULL);
    return 0;
}

typedef struct { int radio, ch; unsigned hop_s; volatile bool stop; bt_run run; bt_cfg cfg; SemaphoreHandle_t done; unsigned hops; volatile int cur; } bt_job;
static void bt_task(void *arg)
{
    bt_job *j=arg;
    bt_sr sr={0};
    int ch=j->ch;
    uint32_t lfsr=0xACE1u+(uint32_t)j->radio*77u;
    while(!j->stop && !j->run.err) {
        j->cur=ch;
        int e=bt_setup(j->radio,bt_hz(ch),&j->cfg);
        if(e) { j->run.err=e; break; }
        sr.nbits=0;
        bt_stream(j->radio,ch,&j->cfg,j->hop_s?j->hop_s*1000u:3600000u,&sr,&j->run,&j->stop,NULL,0);
        if(!j->hop_s) break;
        /* next channel: pseudo-random, the two radios on different sequences */
        lfsr=lfsr*1103515245u+12345u; ch=(int)((lfsr>>16)%79u);
        j->hops++;
    }
    radio_hal_n(j->radio)->standby(radio_hal_n(j->radio)->context);
    xSemaphoreGive(j->done);
    vTaskDelete(NULL);
}
int bthunt_command(int argc,char **argv)
{
    unsigned secs=60, hop=0; int cha=39, chb=58, nnum=0;
    for(int i=1;i<argc;i++) {
        if(!strcmp(argv[i],"hop") && i+1<argc) { hop=(unsigned)atoi(argv[++i]); continue; }
        const int v=atoi(argv[i]);
        if(nnum==0) secs=v>0?(unsigned)v:secs; else if(nnum==1) cha=v; else if(nnum==2) chb=v;
        nnum++;
    }
    if(radio_count()<2 || !radio_ready_n(0) || !radio_ready_n(1) || cha<0 || cha>78 || chb<0 || chb>78) { puts("bthunt: needs both radios and channels 0..78"); return 1; }
    bt_tables();
    const lr2021_iq_rx sa=radio_dev_n(0)->rx, sb=radio_dev_n(1)->rx;
    bt_nlaps=0; bt_hits=0; bt_t0=esp_timer_get_time();
    static bt_job jobs[2];
    for(int r=0;r<2;r++) {
        bt_job *j=&jobs[r];
        SemaphoreHandle_t keep=j->done;
        memset(j,0,sizeof(*j)); j->done=keep?keep:xSemaphoreCreateBinary();
        j->radio=r; j->ch=r?chb:cha; j->hop_s=hop; j->cfg=(bt_cfg){.synclen=0,.pre=8,.len=4000};
        xTaskCreatePinnedToCore(bt_task,r?"btB":"btA",4096,j,4,NULL,r);
    }
    printf("bthunt: A ch %d, B ch %d, %u s%s\n",cha,chb,secs,hop?" hopping":"");
    const int64_t t0=esp_timer_get_time();
    int64_t next=t0+5000000;
    while(esp_timer_get_time()-t0<(int64_t)secs*1000000 && !jobs[0].run.err && !jobs[1].run.err) {
        vTaskDelay(pdMS_TO_TICKS(100));
        if(esp_timer_get_time()<next) continue;
        next+=5000000;
        printf("\n== bthunt t=%us  A ch%-2d %5.0f kbit/s rssi %.0f  B ch%-2d %5.0f kbit/s rssi %.0f  hits %u  LAPs %d\n",
            (unsigned)((esp_timer_get_time()-t0)/1000000),jobs[0].cur,jobs[0].run.bytes*8.0/((esp_timer_get_time()-t0)/1000.0),jobs[0].run.rssi,
            jobs[1].cur,jobs[1].run.bytes*8.0/((esp_timer_get_time()-t0)/1000.0),jobs[1].run.rssi,bt_hits,bt_nlaps);
        taskENTER_CRITICAL(&bt_mux);
        bt_lap snap[BT_MAXLAPS]; const int n=bt_nlaps; memcpy(snap,bt_laps,sizeof(bt_lap)*(size_t)n);
        taskEXIT_CRITICAL(&bt_mux);
        for(int i=0;i<n;i++) {
            const bt_lap *l=&snap[i];
            printf("  LAP %06" PRIX32 "  A x%-4u B x%-4u  last ch A%-2u B%-2u  rssi %.0f  first %5.1fs last %5.1fs%s\n",l->lap,l->n[0],l->n[1],l->ch[0],l->ch[1],l->rssi,
                l->first_ms/1000.0,l->last_ms/1000.0,l->lap==0x9E8B33?"  GIAC (a device is inquiring)":l->lap==0x9E8B00?"  LIAC":"");
        }
    }
    jobs[0].stop=jobs[1].stop=true;
    xSemaphoreTake(jobs[0].done,pdMS_TO_TICKS(2000)); xSemaphoreTake(jobs[1].done,pdMS_TO_TICKS(2000));
    radio_apply_n(0,&sa,NULL); radio_apply_n(1,&sb,NULL);
    printf("bthunt: done, %d LAPs, %u hits, errors A %d B %d\n",bt_nlaps,bt_hits,jobs[0].run.err,jobs[1].run.err);
    return 0;
}

/* ---- btself: radio B sends synthetic access codes, radio A hunts ---------
 * `btself [ch] [secs] [pPOWER half-dB, -39..0]`: B transmits packets holding
 * the GIAC access code and one for LAP 0xC0FFEE (GFSK 1 Mbps, dev 160 kHz,
 * HF PA, default -10 dBm, 2.4 GHz ISM) every 20 ms while A streams raw bits
 * on the same channel. Proves demod, bit order and the BCH search end to end. */
static void bt_put_bits(uint8_t *buf,unsigned *pos,uint64_t v,unsigned n)
{
    for(unsigned i=0;i<n;i++,(*pos)++) if((v>>i)&1u) buf[*pos>>3]|=(uint8_t)(0x80u>>(*pos&7u));
}
typedef struct { int ch, power; unsigned secs, sent, failed; int err; volatile bool stop; SemaphoreHandle_t done; } bt_tx_job;
static void bt_tx_task(void *arg)
{
    bt_tx_job *j=arg; const int r=1;
    const lr2021_iq_hal *h=radio_hal_n(r); lr2021_iq_dev *d=radio_dev_n(r); const lr2021_iq_board *b=radio_board_n(r);
    uint8_t pkt_bytes[40]={0}; unsigned pos=0;
    const uint32_t laps[3]={0x9E8B33u,0xC0FFEEu,0x9E8B33u};
    for(int k=0;k<3;k++) {
        bt_put_bits(pkt_bytes,&pos,bt_sync(laps[k]),64);
        bt_put_bits(pkt_bytes,&pos,(bt_sync(laps[k])>>63)&1u?0x5u:0xAu,4);   /* trailer */
        bt_put_bits(pkt_bytes,&pos,0x3C5A96E1u,32);                            /* filler */
    }
    const unsigned len=(pos+7)/8;
    const uint32_t hz=lr2021_iq_correct_hz(bt_hz(j->ch),b?b->freq_ppb:0);
    const uint8_t type=0x02, freq[4]={(uint8_t)(hz>>24),(uint8_t)(hz>>16),(uint8_t)(hz>>8),(uint8_t)hz};
    const uint8_t mod[9]={(uint8_t)(BT_BPS>>24),(uint8_t)(BT_BPS>>16),(uint8_t)(BT_BPS>>8),(uint8_t)BT_BPS,0,BT_RXBW,
        (uint8_t)(BT_DEV>>16),(uint8_t)(BT_DEV>>8),(uint8_t)BT_DEV};
    const uint8_t pkt[7]={0,16,0,0,0,(uint8_t)len,0};
    const uint8_t sync[9]={0,0,0,0,0,0,0,0,0x80};
    const uint8_t pa[3]={0x80,0x67,28}, power[2]={(uint8_t)(int8_t)j->power,4};
    const uint8_t all[4]={0xFF,0xFF,0xFF,0xFF}, tmo[3]={0,0x01,0x40};
    h->lock(h->context);
    int e=h->standby(h->context);
    if(!e)e=h->write(h->context,0x0207,&type,1);
    if(!e)e=h->write(h->context,0x0240,mod,9);
    if(!e)e=h->write(h->context,0x0241,pkt,7);
    if(!e)e=h->write(h->context,0x0244,sync,9);
    if(!e)e=h->write(h->context,0x0200,freq,4);
    if(!e)e=h->write(h->context,0x0202,pa,3);
    if(!e)e=h->write(h->context,0x0203,power,2);
    h->unlock(h->context);
    const int64_t end=esp_timer_get_time()+(int64_t)j->secs*1000000;
    while(!e && !j->stop && esp_timer_get_time()<end) {
        h->lock(h->context);
        e=raw_cmd(d,0x011F,NULL,0);
        if(!e)e=raw_cmd(d,0x0116,all,4);
        if(!e)e=raw_fifo(d,true,pkt_bytes,len);
        if(!e)e=raw_cmd(d,0x020D,tmo,3);
        uint32_t q=0;
        for(int k=0;!e && k<40 && !(q&(1u<<19));k++) {
            uint8_t irq[4]={0};
            esp_rom_delay_us(250);
            e=raw_read(d,0x0117,irq,4);
            q=((uint32_t)irq[0]<<24)|((uint32_t)irq[1]<<16)|((uint32_t)irq[2]<<8)|irq[3];
        }
        if(q&(1u<<19)) j->sent++; else j->failed++;
        h->unlock(h->context);
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    h->standby(h->context);
    j->err=e;
    xSemaphoreGive(j->done);
    vTaskDelete(NULL);
}
int btself_command(int argc,char **argv)
{
    int ch=39, power=-20; unsigned secs=5, nnum=0;
    for(int i=1;i<argc;i++) {
        if(argv[i][0]=='p') { power=atoi(argv[i]+1); continue; }
        if(nnum==0) ch=atoi(argv[i]); else secs=(unsigned)atoi(argv[i]);
        nnum++;
    }
    if(power>0) power=0;
    if(power<-39) power=-39;
    if(ch<0 || ch>78 || radio_count()<2 || !radio_ready_n(0) || !radio_ready_n(1)) { puts("btself: needs both radios, ch 0..78"); return 1; }
    bt_tables();
    const lr2021_iq_rx sa=radio_dev_n(0)->rx, sb=radio_dev_n(1)->rx;
    bt_nlaps=0; bt_hits=0; bt_t0=esp_timer_get_time();
    bt_cfg c={.synclen=0,.pre=8,.len=4000};
    int e=bt_setup(0,bt_hz(ch),&c);
    if(e) { printf("btself: A setup %d\n",e); return 1; }
    static bt_tx_job tj;
    if(!tj.done) tj.done=xSemaphoreCreateBinary();
    tj.ch=ch; tj.power=power; tj.secs=secs; tj.sent=tj.failed=0; tj.err=0; tj.stop=false;
    xTaskCreatePinnedToCore(bt_tx_task,"bttx",4096,&tj,5,NULL,1);
    bt_sr sr={0}; bt_run r={0};
    bt_stream(0,ch,&c,secs*1000u+200u,&sr,&r,NULL,NULL,0);
    tj.stop=true;
    xSemaphoreTake(tj.done,pdMS_TO_TICKS(2000));
    printf("btself: ch %d power %.1f dBm: B sent %u (failed %u, err %d); A %u bytes, %u frames, %u hits, err %d\n",
        ch,power/2.0,tj.sent,tj.failed,tj.err,r.bytes,r.frames,r.hits,r.err);
    for(int i=0;i<bt_nlaps;i++) printf("  LAP %06" PRIX32 " x%u (bit errors %u)%s\n",bt_laps[i].lap,bt_laps[i].n[0],bt_laps[i].errs,
        bt_laps[i].lap==0x9E8B33?" GIAC":bt_laps[i].lap==0xC0FFEE?" test LAP":"");
    radio_hal_n(0)->standby(radio_hal_n(0)->context);
    radio_apply_n(0,&sa,NULL); radio_apply_n(1,&sb,NULL);
    return 0;
}
