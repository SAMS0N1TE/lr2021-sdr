/* LTE cell search on an LR2021: `cell <MHz> [a|b] [gN] [rKSPS] [cCODE]` and
 * `cellscan <from MHz> <to MHz> [step kHz] [a|b] [gN] [rKSPS] [cCODE] [pPMR]`.
 *
 * Source 0 (raw route 1) streams IQ8 behind an FSK channel filter (default
 * 576 kS/s, code 17 = 513 kHz, what 16 MHz SPI carries on jumper wires). LTE's
 * PSS and SSS sit on the 62 subcarriers around the carrier centre every 5 ms;
 * only the subcarriers inside the filter are used (|f| < 0.95 x filter/2).
 *
 * Detection: the PSS correlation metric |c|^2 / (E_window x E_ref) for each
 * of the three roots is folded over every 5 ms period in the capture (5
 * bursts in 25 ms) and judged by peak-to-mean ratio (PMR) over one period.
 * CFO comes from the two halves of the correlation, averaged over bursts.
 * SSS: the symbol before each PSS (FDD, normal CP), equalized with that
 * burst's PSS channel, tested against 168 N_ID1 x 2 half-frame hypotheses
 * with the half alternating burst to burst; magnitudes summed over bursts.
 * PCI = 3 x N_ID1 + N_ID2. 36.211 6.11.1 and 6.11.2. */
#include "radio.h"
#include "rawlr.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include <math.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_rom_sys.h"

#define MAXS 26000u
#define MAXSYM 70
static float FS=576000.0f; static int SYM=38; static unsigned NSAMP=14515, SKIP=1728, PER=2880; static uint8_t fcode=17;
static float lim_hz=240000.0f;
#define SYM_EXACT (FS/15000.0f)
#define CP_NORMAL (4.6875e-6f*FS)

static int8_t *raw; static size_t raw_bytes, raw_cap;
static float *xr, *xi, *win, *met;
static float pss_f[62]; static bool use_sc[62];
static float pref_r[3][MAXSYM], pref_i[3][MAXSYM], pref_e[3];
static float pd_r[3][62], pd_i[3][62];
static float tables_fs, tables_lim, tables_off=-1, tab_off;

static float filter_hz(uint8_t code)
{
    switch(code) { case 16: return 1025641; case 144: return 888889; case 152: return 666667; case 17: return 512821;
                   case 25: return 384615; case 8: return 1538462; case 136: return 1333333; default: return FS*0.8f; }
}
static void make_tables(void)
{
    if(tables_fs==FS && tables_lim==lim_hz && tables_off==tab_off) return;
    static const int roots[3]={25,29,34};
    for(int n=0;n<62;n++) { pss_f[n]=(float)(n<31?n-31:n-30)*15000.0f; use_sc[n]=fabsf(pss_f[n]+tab_off)<lim_hz; }
    for(int r=0;r<3;r++) {
        const int u=roots[r];
        for(int n=0;n<62;n++) {
            const double a=n<31? -M_PI*u*n*(n+1)/63.0 : -M_PI*u*(n+1)*(n+2)/63.0;
            pd_r[r][n]=(float)cos(a); pd_i[r][n]=(float)sin(a);
        }
        float e=0;
        for(int m=0;m<SYM;m++) {
            double sr=0, si=0;
            for(int n=0;n<62;n++) {
                if(!use_sc[n]) continue;
                const double ph=2*M_PI*pss_f[n]*m/FS, c=cos(ph), s=sin(ph);
                sr+=pd_r[r][n]*c - pd_i[r][n]*s;
                si+=pd_r[r][n]*s + pd_i[r][n]*c;
            }
            pref_r[r][m]=(float)sr; pref_i[r][m]=(float)si; e+=(float)(sr*sr+si*si);
        }
        pref_e[r]=e;
    }
    tables_fs=FS; tables_lim=lim_hz; tables_off=tab_off;
}
static bool sink(void *ctx,const uint8_t *d,size_t n,uint64_t first)
{
    (void)ctx; (void)first;
    if(raw_bytes+n>raw_cap) n=raw_cap-raw_bytes;
    memcpy(raw+raw_bytes,d,n); raw_bytes+=n;
    return raw_bytes<raw_cap;
}
static void dft62(int s,float frac,float *outr,float *outi)
{
    for(int n=0;n<62;n++) {
        if(!use_sc[n]) { outr[n]=outi[n]=0; continue; }
        const float w=-2.0f*(float)M_PI*pss_f[n]/FS;
        float ar=0, ai=0;
        for(int m=0;m<SYM;m++) {
            const float c=cosf(w*m), si=sinf(w*m);
            ar+=xr[s+m]*c - xi[s+m]*si;
            ai+=xr[s+m]*si + xi[s+m]*c;
        }
        const float p=2.0f*(float)M_PI*pss_f[n]*(-frac)/FS, c=cosf(p), si=sinf(p);
        outr[n]=ar*c - ai*si; outi[n]=ar*si + ai*c;
    }
}
static void sss_seq(int n1,int n2,int half,float *d)
{
    static int st[31], ct[31], zt[31]; static bool init;
    if(!init) {
        int x[36];
        x[0]=x[1]=x[2]=x[3]=0; x[4]=1; for(int i=0;i<26;i++) x[i+5]=(x[i+2]+x[i])&1; for(int i=0;i<31;i++) st[i]=1-2*x[i];
        x[0]=x[1]=x[2]=x[3]=0; x[4]=1; for(int i=0;i<26;i++) x[i+5]=(x[i+3]+x[i])&1; for(int i=0;i<31;i++) ct[i]=1-2*x[i];
        x[0]=x[1]=x[2]=x[3]=0; x[4]=1; for(int i=0;i<26;i++) x[i+5]=(x[i+4]+x[i+2]+x[i+1]+x[i])&1; for(int i=0;i<31;i++) zt[i]=1-2*x[i];
        init=true;
    }
    const int qp=n1/30, q=(n1+qp*(qp+1)/2)/30, mp=n1+q*(q+1)/2, m0=mp%31, m1=(m0+mp/31+1)%31;
    for(int n=0;n<31;n++) {
        const int s0=st[(n+m0)%31], s1=st[(n+m1)%31];
        const int c0=ct[(n+n2)%31], c1=ct[(n+n2+3)%31];
        const int z0=zt[(n+(m0%8))%31], z1=zt[(n+(m1%8))%31];
        if(!half) { d[2*n]=(float)(s0*c0); d[2*n+1]=(float)(s1*c1*z0); }
        else      { d[2*n]=(float)(s1*c0); d[2*n+1]=(float)(s0*c1*z1); }
    }
}
typedef struct { int nid2, nid1, half, pci, t, bursts; float pmr, metric, cfo, sss_ratio, dbfs; } cell_hit;
static bool skip_weak_sss; static int corr_stride=1;

static int capture(int radio,uint32_t hz,int gain)
{
    lr2021_iq_rx rx=radio_dev_n(radio)->rx;
    rx.frequency_hz=hz; rx.route=LR2021_IQ_ROUTE_SOURCE0; rx.input_code=fcode; rx.rate_hz=(uint32_t)FS; rx.gain_step=(uint8_t)gain;
    uint16_t errs=0;
    int e=radio_apply_n(radio,&rx,&errs);
    if(e) return e;
    raw_bytes=0; raw_cap=(size_t)(SKIP+NSAMP)*2u;
    static uint8_t stage[3072];
    lr2021_iq_session s={0};
    s.duration_ms=(unsigned)((SKIP+NSAMP)*1000.0f/FS)+8u; s.fifo_capacity=1024; s.max_read=1020; s.check_bytes=2040;
    s.buffer=stage; s.buffer_size=sizeof(stage);
    lr2021_iq_result res;
    e=lr2021_iq_stream_session(radio_hal_n(radio),&s,sink,NULL,&res);
    return raw_bytes>=raw_cap ? 0 : (e?e:-10);
}
static float corr_at(int r,int t)
{
    float cr=0, ci=0;
    for(int m=0;m<SYM;m++) { cr+=xr[t+m]*pref_r[r][m]+xi[t+m]*pref_i[r][m]; ci+=xi[t+m]*pref_r[r][m]-xr[t+m]*pref_i[r][m]; }
    return (cr*cr+ci*ci)/(win[t]*pref_e[r]+1e-9f);
}
static bool analyze(cell_hit *h)
{
    float pw=0;
    for(unsigned k=0;k<NSAMP;k++) { xr[k]=raw[2*(SKIP+k)]; xi[k]=raw[2*(SKIP+k)+1]; pw+=xr[k]*xr[k]+xi[k]*xi[k]; }
    if(tab_off!=0.0f) {
        /* carrier assumed at tune + tab_off: move it to 0 (phasor recurrence, renormalized every 1024) */
        const float w=-2.0f*(float)M_PI*tab_off/FS, cw=cosf(w), sw=sinf(w);
        float pr=1, pi=0;
        for(unsigned k=0;k<NSAMP;k++) {
            const float r=xr[k]*pr-xi[k]*pi; xi[k]=xr[k]*pi+xi[k]*pr; xr[k]=r;
            const float t=pr*cw-pi*sw; pi=pr*sw+pi*cw; pr=t;
            if((k&1023)==1023) { const float m=1.0f/sqrtf(pr*pr+pi*pi); pr*=m; pi*=m; }
        }
    }
    h->dbfs=10.0f*log10f(pw/NSAMP/(127.0f*127.0f)+1e-12f);
    float e=0;
    for(int m=0;m<SYM;m++) e+=xr[m]*xr[m]+xi[m]*xi[m];
    for(unsigned t=0;t+SYM<NSAMP;t++) { win[t]=e; e+=xr[t+SYM]*xr[t+SYM]+xi[t+SYM]*xi[t+SYM]-xr[t]*xr[t]-xi[t]*xi[t]; }
    const int K=(int)((NSAMP-SYM-1)/PER);
    h->bursts=K;
    float bestpmr=0, bestavg=0; int bt=-1, br=-1;
    const unsigned st=corr_stride>1?2u:1u;
    for(int r=0;r<3;r++) {
        for(unsigned t=0;t+SYM<NSAMP;t+=st) met[t]=corr_at(r,(int)t);
        float sum=0, best=0; int tb=-1;
        for(unsigned t=0;t<PER;t+=st) {
            float s=0; for(int k=0;k<K;k++) s+=met[t+k*PER];
            sum+=s; if(s>best) { best=s; tb=(int)t; }
        }
        const float pmr=best/(sum/(PER/st)+1e-12f);
        if(st>1 && tb>=0) for(int d=-1;d<=1;d+=2) {
            const int tt=tb+d;
            if(tt<0 || tt>=(int)PER) continue;
            float s=0; for(int k=0;k<K;k++) s+=corr_at(r,tt+k*(int)PER);
            if(s>best) { best=s; tb=tt; }
        }
        if(pmr>bestpmr) { bestpmr=pmr; bt=tb; br=r; bestavg=best/K; }
    }
    h->pmr=bestpmr; h->metric=bestavg; h->nid2=br; h->t=bt; h->nid1=-1;
    if(bt<0) return false;
    if(skip_weak_sss && bestpmr<8.0f) return true;
    /* CFO averaged over bursts */
    float pr_=0, pi_=0;
    for(int k=0;k<K;k++) {
        const int t=bt+k*(int)PER;
        float ar=0, ai=0, b_r=0, bi=0;
        for(int m=0;m<SYM;m++) {
            const float cr=xr[t+m]*pref_r[br][m]+xi[t+m]*pref_i[br][m], ci=xi[t+m]*pref_r[br][m]-xr[t+m]*pref_i[br][m];
            if(m<SYM/2) { ar+=cr; ai+=ci; } else { b_r+=cr; bi+=ci; }
        }
        pr_+=b_r*ar+bi*ai; pi_+=bi*ar-b_r*ai;
    }
    h->cfo=atan2f(pi_,pr_)/(2.0f*(float)M_PI*(SYM/2)/FS);
    for(unsigned k=0;k<NSAMP;k++) {
        const float p=-2.0f*(float)M_PI*h->cfo*k/FS, c=cosf(p), s=sinf(p);
        const float r=xr[k]*c - xi[k]*s; xi[k]=xr[k]*s + xi[k]*c; xr[k]=r;
    }
    /* SSS over bursts */
    static float yr[8][62];
    int used=0;
    for(int k=0;k<K && used<8;k++) {
        const int tp=bt+k*(int)PER;
        const float ts=(float)tp-(SYM_EXACT+CP_NORMAL);
        if(ts<1) continue;
        const int si=(int)floorf(ts+0.5f);
        float pr[62], pi[62], sr[62], sii[62];
        dft62(tp,0.0f,pr,pi);
        dft62(si,(float)si-ts,sr,sii);
        for(int n=0;n<62;n++) {
            const float hr=pr[n]*pd_r[br][n]+pi[n]*pd_i[br][n], hi=pi[n]*pd_r[br][n]-pr[n]*pd_i[br][n];
            yr[used][n]=sr[n]*hr+sii[n]*hi;
        }
        used++;
    }
    if(!used) return true;
    float b1=0, b2=0; int bn=-1, bh=0;
    float d0[62], d1[62];
    for(int n1=0;n1<168;n1++) {
        sss_seq(n1,br,0,d0); sss_seq(n1,br,1,d1);
        for(int h0=0;h0<2;h0++) {
            float tot=0;
            for(int k=0;k<used;k++) {
                const float *d=((h0+k)&1)?d1:d0;
                float acc=0; for(int n=0;n<62;n++) acc+=yr[k][n]*d[n];
                tot+=fabsf(acc);
            }
            if(tot>b1) { b2=b1; b1=tot; bn=n1; bh=h0; } else if(tot>b2) b2=tot;
        }
    }
    h->nid1=bn; h->half=bh; h->sss_ratio=b2>0?b1/b2:0; h->pci=bn>=0?3*bn+br:-1;
    return true;
}
static bool ensure_mem(void)
{
    make_tables();
    if(!raw) raw=heap_caps_malloc(MAXS*2u+4096u,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(!xr) xr=heap_caps_malloc(MAXS*sizeof(float),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(!xi) xi=heap_caps_malloc(MAXS*sizeof(float),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(!win) win=heap_caps_malloc(MAXS*sizeof(float),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(!met) met=heap_caps_malloc(MAXS*sizeof(float),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    return raw && xr && xi && win && met;
}
static void print_hit(uint32_t hz,const cell_hit *h,unsigned ms)
{
    printf("cell %.1f MHz: dBFS %.1f root %d PMR %.1f metric %.3f bursts %d cfo %+.0f Hz",hz/1e6,h->dbfs,h->nid2,h->pmr,h->metric,h->bursts,h->cfo);
    if(h->nid1>=0) printf(" | SSS N_ID1 %d half %d ratio %.2f -> PCI %d",h->nid1,h->half,h->sss_ratio,h->pci);
    printf(" (%u ms)\n",ms);
}
static void rate_set(unsigned r,int c,float ms)
{
    FS=r*1000.0f; fcode=(uint8_t)c; SYM=(int)(FS/15000.0f); if(SYM>MAXSYM) SYM=MAXSYM;
    NSAMP=(unsigned)(FS*ms/1000.0f); SKIP=(unsigned)(FS*0.003f); PER=(unsigned)(FS/200.0f+0.5f);
    if(SKIP+NSAMP>MAXS) NSAMP=MAXS-SKIP;
    float f=filter_hz(fcode)*0.5f*0.95f; if(f>FS*0.5f*0.95f) f=FS*0.5f*0.95f;
    lim_hz=f;
}
static void set_rate(int argc,char **argv,int first)
{
    unsigned r=576; int c=17;
    for(int i=first;i<argc;i++) { if(argv[i][0]=='r') r=(unsigned)atoi(argv[i]+1); if(argv[i][0]=='c') c=atoi(argv[i]+1); }
    if(r<200 || r>1000) r=576;
    rate_set(r,c,25.2f);
}
int cell_command(int argc,char **argv)
{
    if(argc<2) { puts("usage: cell <MHz> [a|b] [gN 0=AGC..13] [rKSPS 576] [cCODE 17]"); return 1; }
    int radio=radio_count()>1?1:0, gain=0;
    const uint32_t hz=(uint32_t)(atof(argv[1])*1e6+0.5);
    for(int i=2;i<argc;i++) { if(!strcmp(argv[i],"a")) radio=0; else if(!strcmp(argv[i],"b")) radio=1; else if(argv[i][0]=='g') gain=atoi(argv[i]+1); }
    set_rate(argc,argv,2);
    if(!radio_ready_n(radio) || !ensure_mem()) { puts("cell: radio not ready or no memory"); return 1; }
    const lr2021_iq_rx saved=radio_dev_n(radio)->rx;
    const int64_t t0=esp_timer_get_time();
    int e=capture(radio,hz,gain);
    if(e) { printf("cell: capture failed %d (bytes %u of %u)\n",e,(unsigned)raw_bytes,(unsigned)raw_cap); radio_apply_n(radio,&saved,NULL); return 1; }
    const int64_t t1=esp_timer_get_time();
    cell_hit h={0};
    make_tables();
    analyze(&h);
    const int64_t t2=esp_timer_get_time();
    print_hit(hz,&h,(unsigned)((t2-t0)/1000));
    printf("cell: capture %u ms, analyze %u ms\n",(unsigned)((t1-t0)/1000),(unsigned)((t2-t1)/1000));
    radio_apply_n(radio,&saved,NULL);
    return 0;
}
int cellscan_command(int argc,char **argv)
{
    if(argc<3) { puts("usage: cellscan <from MHz> <to MHz> [step kHz, default 100] [a|b] [gN] [rKSPS] [cCODE] [pPMR, default 8]"); return 1; }
    const uint32_t from=(uint32_t)(atof(argv[1])*1e6+0.5), to=(uint32_t)(atof(argv[2])*1e6+0.5);
    uint32_t step=100000; int radio=radio_count()>1?1:0, gain=0; float thr=8;
    for(int i=3;i<argc;i++) {
        if(!strcmp(argv[i],"a")) radio=0; else if(!strcmp(argv[i],"b")) radio=1;
        else if(argv[i][0]=='g') gain=atoi(argv[i]+1); else if(argv[i][0]=='p') thr=(float)atof(argv[i]+1);
        else if(argv[i][0]!='r' && argv[i][0]!='c') step=(uint32_t)atoi(argv[i])*1000u;
    }
    if(to<from || !step || (to-from)/step>2000) { puts("cellscan: at most 2000 steps"); return 1; }
    set_rate(argc,argv,3);
    if(!radio_ready_n(radio) || !ensure_mem()) { puts("cellscan: radio not ready or no memory"); return 1; }
    const lr2021_iq_rx saved=radio_dev_n(radio)->rx;
    unsigned hits=0, fails=0;
    for(uint32_t hz=from;hz<=to;hz+=step) {
        const int64_t t0=esp_timer_get_time();
        if(capture(radio,hz,gain)) { fails++; continue; }
        cell_hit h={0};
        analyze(&h);
        if(h.pmr>=thr) { hits++; print_hit(hz,&h,(unsigned)((esp_timer_get_time()-t0)/1000)); }
    }
    printf("cellscan: %.1f..%.1f MHz done, %u hits, %u capture failures\n",from/1e6,to/1e6,hits,fails);
    radio_apply_n(radio,&saved,NULL);
    return 0;
}

/* ---- cellwatch: both radios at once --------------------------------------
 * `cellwatch [secs] [swap] [base S]`: radio B sweeps the US cellular downlink
 * bands (600 B71, 700 B12/13/14/17, 850 B5) in 200 kHz steps with
 * GetRssiInst behind a 384 kHz GFSK filter and keeps an ASCII spectrum, while
 * radio A works through B's blocks (`swap` trades the roles): LTE PSS/SSS on
 * wide blocks (PCI, CFO) and GSM FCCH on narrow carriers. Alarms: any GSM
 * carrier (US 2G is off, so 2G
 * is what an IMSI catcher downgrades phones to), an LTE cell whose frequency
 * error sits far from the other cells' median (real eNodeBs hold 50 ppb), and
 * a new PCI or a PCI change after the baseline period. */
typedef struct { uint32_t lo, hi; const char *name; } cw_band;
static const cw_band CW_BANDS[]={{617000000u,652000000u,"600"},{728000000u,768000000u,"700"},{869000000u,894000000u,"850"}};
#define CW_NB (int)(sizeof(CW_BANDS)/sizeof(CW_BANDS[0]))
#define CW_STEP 200000u
#define CW_MAXBINS 640
static float cw_db[CW_MAXBINS]; static uint32_t cw_hz[CW_MAXBINS]; static volatile int cw_n; static volatile unsigned cw_seq; static volatile float cw_ms;
typedef struct { int radio; volatile bool stop; int err; SemaphoreHandle_t done; } cw_job;

static float cw_rssi(lr2021_iq_dev *d)
{
    uint8_t rs[2]={0};
    if(raw_read(d,0x020B,rs,2)) return -200.0f;
    return -(float)((((unsigned)rs[0])<<1)|(rs[1]&1u))/2.0f;
}
static void cw_sweep_task(void *arg)
{
    cw_job *j=arg; const int r=j->radio;
    const lr2021_iq_hal *h=radio_hal_n(r); lr2021_iq_dev *d=radio_dev_n(r); const lr2021_iq_board *b=radio_board_n(r);
    const lr2021_iq_rx saved=d->rx;
    lr2021_iq_rx rx=saved; rx.frequency_hz=750000000u; rx.gain_step=0; rx.boost=7;
    int e=radio_apply_n(r,&rx,NULL);
    const uint32_t bps=100000u, dev=50000u;
    const uint8_t type=0x02, stby=1, cont[3]={0xFF,0xFF,0xFF};
    const uint8_t mod[9]={(uint8_t)(bps>>24),(uint8_t)(bps>>16),(uint8_t)(bps>>8),(uint8_t)bps,0,25,(uint8_t)(dev>>16),(uint8_t)(dev>>8),(uint8_t)dev};
    if(!e) {
        h->lock(h->context);
        e=raw_cmd(d,0x0128,&stby,1);
        if(!e)e=h->write(h->context,0x0207,&type,1);
        if(!e)e=h->write(h->context,0x0240,mod,9);
        h->unlock(h->context);
    }
    static float tmp[CW_MAXBINS]; static uint32_t thz[CW_MAXBINS];
    while(!e && !j->stop) {
        const int64_t t0=esp_timer_get_time(); int n=0;
        for(int bi=0;bi<CW_NB && !e;bi++)
            for(uint32_t hz=CW_BANDS[bi].lo;hz<=CW_BANDS[bi].hi && n<CW_MAXBINS && !e;hz+=CW_STEP) {
                const uint32_t t=lr2021_iq_correct_hz(hz,b?b->freq_ppb:0);
                const uint8_t f[4]={(uint8_t)(t>>24),(uint8_t)(t>>16),(uint8_t)(t>>8),(uint8_t)t};
                h->lock(h->context);
                e=raw_cmd(d,0x0128,&stby,1);
                if(!e)e=raw_cmd(d,0x0200,f,4);
                if(!e)e=raw_cmd(d,0x020C,cont,3);
                h->unlock(h->context);
                esp_rom_delay_us(400);
                float acc=0;
                for(int k=0;k<4;k++) {
                    h->lock(h->context); const float v=cw_rssi(d); h->unlock(h->context);
                    acc+=powf(10.0f,v/10.0f); esp_rom_delay_us(60);
                }
                tmp[n]=10.0f*log10f(acc/4.0f); thz[n]=hz; n++;
            }
        memcpy(cw_db,tmp,(size_t)n*sizeof(float)); memcpy(cw_hz,thz,(size_t)n*sizeof(uint32_t));
        cw_n=n; cw_ms=(float)(esp_timer_get_time()-t0)/1000.0f; cw_seq++;
        vTaskDelay(1);
    }
    h->lock(h->context); raw_cmd(d,0x0128,&stby,1); h->unlock(h->context);
    radio_apply_n(r,&saved,NULL);
    j->err=e;
    xSemaphoreGive(j->done);
    vTaskDelete(NULL);
}

/* GSM FCCH: a pure tone 67.7 kHz above the carrier for one 577 us burst,
 * about every 46 ms. Window ratio |X(f0)|^2 / (W x E) is near 1 on the burst
 * and small on GMSK data, LTE or noise; a steady spur is rejected because it
 * fills every window. */
static int fcch_scan(float *best_ratio,float *high_frac)
{
    for(unsigned k=0;k<NSAMP;k++) { xr[k]=raw[2*(SKIP+k)]; xi[k]=raw[2*(SKIP+k)+1]; }
    const int W=(int)(FS*0.0005f), hop=W/2;
    static float tc[3][320], ts[3][320];
    static float tfs;
    if(tfs!=FS) {
        for(int c=0;c<3;c++) for(int m=0;m<W && m<320;m++) {
            const float w=-2.0f*(float)M_PI*(67708.0f+(float)(c-1)*2000.0f)*m/FS;
            tc[c][m]=cosf(w); ts[c][m]=sinf(w);
        }
        tfs=FS;
    }
    int windows=0, high=0, bursts=0, last_hi=-100000; float best=0;
    for(int t=0;t+W<(int)NSAMP;t+=hop) {
        float e=0; for(int m=0;m<W;m++) e+=xr[t+m]*xr[t+m]+xi[t+m]*xi[t+m];
        float rbest=0;
        for(int c=0;c<3;c++) {
            float ar=0, ai=0;
            for(int m=0;m<W;m++) { ar+=xr[t+m]*tc[c][m]-xi[t+m]*ts[c][m]; ai+=xr[t+m]*ts[c][m]+xi[t+m]*tc[c][m]; }
            const float rr=(ar*ar+ai*ai)/((float)W*e+1e-9f);
            if(rr>rbest) rbest=rr;
        }
        windows++;
        if(rbest>best) best=rbest;
        if(rbest>0.5f) { high++; if(t-last_hi>(int)(FS*0.003f)) bursts++; last_hi=t; }
    }
    *best_ratio=best; *high_frac=windows?(float)high/windows:0;
    return (*high_frac<0.1f)?bursts:0;
}

typedef struct { uint32_t hz; int pci; float pmr, dbfs, cfo_sum; unsigned n, miss; uint32_t first_s, last_s; uint8_t kind; bool cfo_alert; } cw_cell;
enum { CW_LTE=0, CW_GSM=1, CW_NOSYNC=2, CW_DEAD=3 };
#define CW_MAXCELLS 64
static cw_cell cw_tab[CW_MAXCELLS]; static int cw_ncell;
static unsigned cw_alerts;

static cw_cell *cw_find(uint32_t hz,uint8_t kind,int pci)
{
    for(int i=0;i<cw_ncell;i++) {
        cw_cell *c=&cw_tab[i];
        const uint32_t dh=c->hz>hz?c->hz-hz:hz-c->hz;
        if(c->kind==kind && dh<=50000u && (pci<0 || c->pci==pci)) return c;
    }
    return NULL;
}
static cw_cell *cw_add(uint32_t hz,uint8_t kind,int pci,uint32_t now)
{
    if(cw_ncell>=CW_MAXCELLS) return NULL;
    cw_cell *c=&cw_tab[cw_ncell++];
    memset(c,0,sizeof(*c)); c->hz=hz; c->kind=kind; c->pci=pci; c->first_s=now; c->last_s=now;
    return c;
}
static void cw_alert(uint32_t now,const char *fmt,uint32_t hz,int a,int b)
{
    cw_alerts++;
    printf("!! ALERT t=%us %.1f MHz: ",(unsigned)now,hz/1e6);
    printf(fmt,a,b);
    putchar('\n');
}
static bool cw_lte(int radio,uint32_t hz,cell_hit *h)
{
    rate_set(576,17,25.2f); tab_off=0; make_tables();
    if(capture(radio,hz,0)) return false;
    memset(h,0,sizeof(*h)); skip_weak_sss=true; analyze(h); skip_weak_sss=false;
    return true;
}
/* One capture, five carrier hypotheses: tune-200k .. tune+200k on the 100 kHz raster.
 * Returns the best hypothesis' centre in *centre. */
static bool cw_lte_wide(int radio,uint32_t hz,cell_hit *best,uint32_t *centre)
{
    rate_set(576,17,15.5f);   /* 3 bursts, stride 2: a fast first look */
    if(capture(radio,hz,0)) return false;
    memset(best,0,sizeof(*best)); *centre=hz;
    skip_weak_sss=true; corr_stride=2;
    for(int o=-2;o<=2;o++) {
        cell_hit h={0};
        tab_off=(float)o*100000.0f; make_tables();
        analyze(&h);
        if(h.pmr>best->pmr) { *best=h; *centre=(uint32_t)((int32_t)hz+o*100000); }
        vTaskDelay(1);
    }
    skip_weak_sss=false; corr_stride=1; tab_off=0;
    return true;
}
static int cw_gsm(int radio,uint32_t hz,float *ratio,float *frac)
{
    rate_set(400,25,57.0f);
    if(capture(radio,hz,0)) return -1;
    return fcch_scan(ratio,frac);
}
static void cw_record_lte(uint32_t hz,const cell_hit *h,uint32_t now,uint32_t base)
{
    cw_cell *c=cw_find(hz,CW_LTE,h->pci);
    if(!c) {
        cw_cell *other=cw_find(hz,CW_LTE,-1);
        if(now>=base) {
            if(other) cw_alert(now,"PCI change %d -> %d (new cell on a known carrier)",hz,other->pci,h->pci);
            else cw_alert(now,"new LTE cell PCI %d after baseline%.0d",hz,h->pci,0);
        }
        c=cw_add(hz,CW_LTE,h->pci,now);
        if(!c) return;
    }
    c->n++; c->miss=0; c->last_s=now; c->pmr=h->pmr; c->dbfs=h->dbfs; c->cfo_sum+=h->cfo;
}
static void cw_cfo_check(uint32_t now)
{
    float v[CW_MAXCELLS]; int m=0;
    for(int i=0;i<cw_ncell;i++) if(cw_tab[i].kind==CW_LTE && cw_tab[i].n>=2) v[m++]=cw_tab[i].cfo_sum/cw_tab[i].n;
    if(m<3) return;
    for(int i=1;i<m;i++) { const float x=v[i]; int k=i-1; while(k>=0 && v[k]>x) { v[k+1]=v[k]; k--; } v[k+1]=x; }
    const float med=v[m/2];
    for(int i=0;i<cw_ncell;i++) {
        cw_cell *c=&cw_tab[i];
        if(c->kind!=CW_LTE || c->n<3 || c->cfo_alert) continue;
        const float off=c->cfo_sum/c->n-med;
        if(fabsf(off)>1500.0f) { c->cfo_alert=true; cw_alert(now,"PCI %d frequency error %+d Hz from the network median",c->hz,c->pci,(int)off); }
    }
}
typedef struct { uint32_t lo, hi, peak_hz; float peak; int band; } cw_block;
static int cw_find_blocks(const float *db,const uint32_t *hz,int n,float *floors,cw_block *out,int max)
{
    int nb=0, i0=0;
    for(int bi=0;bi<CW_NB;bi++) {
        int i1=i0; while(i1<n && hz[i1]<=CW_BANDS[bi].hi && hz[i1]>=CW_BANDS[bi].lo) i1++;
        float s[256]; int m=0;
        for(int i=i0;i<i1 && m<256;i++) s[m++]=db[i];
        for(int i=1;i<m;i++) { const float x=s[i]; int k=i-1; while(k>=0 && s[k]>x) { s[k+1]=s[k]; k--; } s[k+1]=x; }
        const float fl=m?s[m/5]:-120.0f, thr=fl+8.0f;
        floors[bi]=fl;
        for(int i=i0;i<i1;) {
            if(db[i]<thr) { i++; continue; }
            int k=i; float pk=db[i]; uint32_t pkhz=hz[i];
            while(k+1<i1 && (db[k+1]>=thr || (k+2<i1 && db[k+2]>=thr))) { k++; if(db[k]>pk) { pk=db[k]; pkhz=hz[k]; } }
            if(nb<max) { out[nb].lo=hz[i]; out[nb].hi=hz[k]; out[nb].peak=pk-fl; out[nb].peak_hz=pkhz; out[nb].band=bi; nb++; }
            i=k+1;
        }
        i0=i1;
    }
    return nb;
}
static void cw_print(const float *db,const uint32_t *hz,int n,const float *floors,uint32_t now,unsigned sweeps,int nb)
{
    static const char ramp[]=" .:-=+*#%@";
    printf("\n== cellwatch t=%us  A: %u sweeps, %.0f ms each, %d blocks  B: %d cells  alerts %u\n",(unsigned)now,sweeps,cw_ms,nb,cw_ncell,cw_alerts);
    int i0=0;
    for(int bi=0;bi<CW_NB;bi++) {
        char line[160]; int L=0;
        int i1=i0; while(i1<n && hz[i1]<=CW_BANDS[bi].hi) i1++;
        for(int i=i0;i<i1 && L<150;i+=2) {
            float v=db[i]; if(i+1<i1 && db[i+1]>v) v=db[i+1];
            int q=(int)((v-floors[bi])/2.5f); if(q<0) q=0; if(q>9) q=9;
            line[L++]=ramp[q];
        }
        line[L]=0;
        printf("%s %5.0f |%s| %.0f  floor %.0f dBm\n",CW_BANDS[bi].name,CW_BANDS[bi].lo/1e6,line,CW_BANDS[bi].hi/1e6,floors[bi]);
        i0=i1;
    }
    int frag=0; for(int i=0;i<cw_ncell;i++) if(cw_tab[i].kind==CW_NOSYNC && cw_tab[i].cfo_sum<3.0e6f) frag++;
    printf("   MHz   kind  PCI  PMR   dBFS  CFO Hz  seen  first  last   (%d narrow blocks without LTE sync hidden)", frag); putchar(10);
    for(int i=0;i<cw_ncell;i++) {
        const cw_cell *c=&cw_tab[i];
        if(c->kind==CW_DEAD) continue;
        const char *k=c->kind==CW_LTE?"LTE ":c->kind==CW_GSM?"GSM!":"----";
        if(c->kind==CW_LTE)
            printf("  %6.1f  %s  %3d  %5.1f %5.1f  %+6.0f  %4u  %4us %4us%s%s\n",c->hz/1e6,k,c->pci,c->pmr,c->dbfs,c->n?c->cfo_sum/c->n:0,c->n,
                (unsigned)c->first_s,(unsigned)c->last_s,c->miss?"  (missed)":"",c->cfo_alert?"  FREQ!":"");
        else if(c->kind==CW_GSM)
            printf("  %6.1f  %s   --  FCCH bursts %u  ratio %.2f  %4us %4us\n",c->hz/1e6,k,c->n,c->pmr,(unsigned)c->first_s,(unsigned)c->last_s);
        else if(c->cfo_sum>=3.0e6f)
            printf("  %6.1f  %s   --  no LTE sync (%.1f MHz wide block, +%.0f dB)\n",c->hz/1e6,k,c->cfo_sum/1e6,c->dbfs);
    }
}
int cellwatch_command(int argc,char **argv)
{
    unsigned secs=120, base=60; int sweeper=1;   /* A (quieter board) checks, B sweeps */
    for(int i=1;i<argc;i++) {
        if(!strcmp(argv[i],"swap")) sweeper=0;
        else if(!strcmp(argv[i],"base") && i+1<argc) base=(unsigned)atoi(argv[++i]);
        else if(atoi(argv[i])>0) secs=(unsigned)atoi(argv[i]);
    }
    const int checker=!sweeper;
    if(radio_count()<2 || !radio_ready_n(0) || !radio_ready_n(1) || !ensure_mem()) { puts("cellwatch: needs both radios ready"); return 1; }
    const lr2021_iq_rx saved=radio_dev_n(checker)->rx;
    cw_ncell=0; cw_alerts=0; cw_n=0; cw_seq=0;
    static cw_job job; job.radio=sweeper; job.stop=false; job.err=0;
    if(!job.done) job.done=xSemaphoreCreateBinary();
    if(xTaskCreatePinnedToCore(cw_sweep_task,"cwsweep",4096,&job,5,NULL,1)!=pdPASS) { puts("cellwatch: no task"); return 1; }
    printf("cellwatch: radio %c sweeps %d bands, radio %c checks blocks, %u s, alarms arm after one full blind round and %u s\n",'A'+sweeper,CW_NB,'A'+checker,secs,base);
    const int64_t t0=esp_timer_get_time();
    unsigned last_seq=0, pass=0, blind_rounds=0; int blind_band=0; uint32_t blind_pos=200000u;
    static float db[CW_MAXBINS]; static uint32_t hz[CW_MAXBINS];
    float floors[CW_NB];
    cw_block blk[48];
    while((esp_timer_get_time()-t0)/1000000 < (int64_t)secs && !job.err) {
        while(cw_seq==last_seq && !job.err) vTaskDelay(pdMS_TO_TICKS(20));
        last_seq=cw_seq;
        const int n=cw_n;
        memcpy(db,cw_db,(size_t)n*sizeof(float)); memcpy(hz,cw_hz,(size_t)n*sizeof(uint32_t));
        const int nb=cw_find_blocks(db,hz,n,floors,blk,48);
        const uint32_t armed=(blind_rounds>=1 && (esp_timer_get_time()-t0)/1000000>=(int64_t)base)?0u:0xFFFFFFFFu;
        for(int bi=0;bi<nb && (esp_timer_get_time()-t0)/1000000 < (int64_t)secs;bi++) {
            const cw_block *B=&blk[bi];
            const uint32_t width=B->hi-B->lo+CW_STEP;
            uint32_t now=(uint32_t)((esp_timer_get_time()-t0)/1000000);
            if(width>=1000000u) {
                /* known cells in this block: re-verify them */
                bool known=false;
                for(int i=0;i<cw_ncell;i++) {
                    cw_cell *c=&cw_tab[i];
                    if(c->kind!=CW_LTE || c->hz<B->lo || c->hz>B->hi) continue;
                    known=true;
                    cell_hit h;
                    if(cw_lte(checker,c->hz,&h) && h.pmr>=8.0f) cw_record_lte(c->hz,&h,now,armed);
                    else if(++c->miss>=2 && c->n<2) c->kind=CW_DEAD;   /* one sighting that never repeats: a wrong-raster hit */
                    vTaskDelay(1);
                }
                cw_cell *ns=NULL;
                for(int i=0;i<cw_ncell && !ns;i++)
                    if(cw_tab[i].kind==CW_NOSYNC && cw_tab[i].hz+500000u>=B->lo && cw_tab[i].hz<=B->hi+500000u) ns=&cw_tab[i];
                if(ns) { ns->last_s=now; ns->n++; }
                if(known || (ns && pass%5)) continue;
                /* search: block centre and 5/10 MHz carrier centres from each edge, +-300 kHz on the 100 kHz raster */
                uint32_t cand[6]; int nc=0;
                const uint32_t lo=B->lo-CW_STEP/2, hi=B->hi+CW_STEP/2;
                cand[nc++]=(lo+hi)/2;
                if(width>6000000u) { cand[nc++]=lo+2500000u; cand[nc++]=lo+5000000u; cand[nc++]=hi-5000000u; cand[nc++]=hi-2500000u; }
                bool found=false;
                for(int ci=0;ci<nc && !found;ci++) {
                    const uint32_t c0=(cand[ci]+50000u)/100000u*100000u;
                    static const int offs[3]={0,5,-5};
                    for(int oi=0;oi<3 && !found;oi++) {
                        cell_hit h; uint32_t fc;
                        if(cw_lte_wide(checker,(uint32_t)((int32_t)c0+offs[oi]*100000),&h,&fc) && h.pmr>=8.0f) {
                            if(cw_lte(checker,fc,&h) && h.pmr>=12.0f && h.sss_ratio>1.3f) { cw_record_lte(fc,&h,now,armed); found=true; }
                        }
                    }
                }
                if(!found && !ns) {
                    cw_cell *c=cw_add((B->lo+B->hi)/2/100000u*100000u,CW_NOSYNC,-1,now);
                    if(c) { c->cfo_sum=(float)width; c->dbfs=B->peak; }
                }
            } else if(B->band==2) {
                /* narrow carrier in the 850 band: GSM channels sit on this 200 kHz grid (869.2 + 0.2 n) */
                float ratio=0, frac=0;
                const int bursts=cw_gsm(checker,B->peak_hz,&ratio,&frac);
                if(bursts>0) {
                    cw_cell *c=cw_find(B->peak_hz,CW_GSM,-1);
                    if(!c) { c=cw_add(B->peak_hz,CW_GSM,-1,now); cw_alert(now,"GSM carrier: FCCH seen (%d bursts). US 2G is off: possible IMSI catcher%.0d",B->peak_hz,bursts,0); }
                    if(c) { c->n+=(unsigned)bursts; c->pmr=ratio; c->last_s=now; }
                }
            }
        }
        /* blind scan: weak cells sit under A's power threshold; 8 wide captures per pass cover 4 MHz */
        for(int k=0;k<8 && (esp_timer_get_time()-t0)/1000000 < (int64_t)secs;k++) {
            const uint32_t f=CW_BANDS[blind_band].lo+blind_pos;
            blind_pos+=500000u;
            if(CW_BANDS[blind_band].lo+blind_pos>CW_BANDS[blind_band].hi) { blind_pos=200000u; blind_band=(blind_band+1)%CW_NB; if(!blind_band) blind_rounds++; }
            if(cw_find(f,CW_LTE,-1) || cw_find(f+100000u,CW_LTE,-1) || cw_find(f-100000u,CW_LTE,-1) || cw_find(f+200000u,CW_LTE,-1) || cw_find(f-200000u,CW_LTE,-1)) continue;
            cell_hit h; uint32_t fc;
            if(cw_lte_wide(checker,f,&h,&fc) && h.pmr>=8.0f) {
                if(cw_lte(checker,fc,&h) && h.pmr>=12.0f && h.sss_ratio>1.3f) cw_record_lte(fc,&h,(uint32_t)((esp_timer_get_time()-t0)/1000000),armed);
            }
        }
        cw_cfo_check((uint32_t)((esp_timer_get_time()-t0)/1000000));
        pass++;
        cw_print(db,hz,n,floors,(uint32_t)((esp_timer_get_time()-t0)/1000000),cw_seq,nb);
        printf("   blind scan: %s %.1f MHz, %u full rounds\n",CW_BANDS[blind_band].name,(CW_BANDS[blind_band].lo+blind_pos)/1e6,blind_rounds);
    }
    job.stop=true;
    xSemaphoreTake(job.done,pdMS_TO_TICKS(3000));
    radio_apply_n(checker,&saved,NULL);
    printf("cellwatch: done, %d entries, %u alerts, sweeper err %d\n",cw_ncell,cw_alerts,job.err);
    return 0;
}
