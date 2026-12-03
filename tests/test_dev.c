/* SPDX-License-Identifier: MIT */
#include "lr2021_iq_tx.h"
#include "lr2021_sim.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(x) do {if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)

typedef struct { uint64_t pairs, next, gaps; uint32_t last; size_t blocks, stop_after; int requests; } counter;
static bool count(void *c, const uint8_t *p, size_t n, uint64_t first)
{
    counter *k=c;
    if(first!=k->pairs || n%4 || (k->stop_after && k->blocks+1>=k->stop_after))return false;
    for(size_t i=0;i<n;i+=4) {
        uint32_t v=(uint32_t)(p[i]|p[i+1]<<8)|((uint32_t)(p[i+2]|p[i+3]<<8)<<16);
        if(k->pairs && v!=k->last+1)k->gaps++;
        k->last=v; k->pairs++;
    }
    k->blocks++;
    return true;
}
/* Two-byte pairs from the simulator's counter: byte 0 is the pair index. */
static unsigned iq8_gaps;
static uint8_t iq8_last;
static bool iq8_count(void *c, const uint8_t *p, size_t n, uint64_t first)
{
    uint64_t *pairs=c;
    if(first!=*pairs || n%2)return false;
    for(size_t i=0;i<n;i+=2) {
        if(*pairs && p[i]!=(uint8_t)(iq8_last+1))iq8_gaps++;
        iq8_last=p[i]; ++*pairs;
    }
    return true;
}
/* HAL write that answers CalibFE with refuse_code and passes the rest on. */
static int (*refuse_next)(void *, uint16_t, const uint8_t *, size_t);
static int refuse_code;
static int refuse_cal(void *c, uint16_t op, const uint8_t *a, size_t n)
{ return op==0x0123 ? refuse_code : refuse_next(c,op,a,n); }
static bool gain(void *c, uint8_t *step, uint8_t *boost)
{
    counter *k=c;
    if(k->blocks!=3 || k->requests)return false;
    k->requests++; *step=12; *boost=0; return true;
}
int main(void)
{
    static lr2021_sim sim; static lr2021_iq_dev dev;
    lr2021_sim_init(&sim);
    lr2021_iq_bus bus=lr2021_sim_bus(&sim);
    const lr2021_iq_board board={.tcxo=1,.tcxo_voltage=7,.tcxo_ticks=32768,.rfsw_count=1,
        .rfsw={{8,2,3}}};
    lr2021_iq_rx rx={154785000,31250,13,0,LR2021_IQ_PATH_AUTO,0,0,0};
    CHECK(lr2021_iq_rate(31250)==125000 && lr2021_iq_rate(62500)==250000 && lr2021_iq_rate(125000)==500000 && !lr2021_iq_rate(100000));
    CHECK(lr2021_iq_bandwidth(250000)==62500 && lr2021_iq_path(2400000000u,2)==1 && !lr2021_iq_path(1499999999u,2));
    CHECK(!lr2021_iq_dev_open(&dev,&bus,&board,&rx));
    CHECK(dev.profile.configured && dev.profile.fw_minor==24 && sim.lora_bw==2 && sim.step==13);
    CHECK(sim.freq==154785000 && sim.path==0 && !dev.errors);

    /* Tuning limits: 100 MHz configures with IMG_CAL reported, 99 MHz and
     * 2741 MHz are refused before touching the radio. */
    rx.frequency_hz=100000000;
    CHECK(!lr2021_iq_dev_configure(&dev,&rx) && dev.errors==LR2021_IQ_ERR_IMG_CAL);
    rx.frequency_hz=99999999; CHECK(lr2021_iq_dev_configure(&dev,&rx)==LR2021_IQ_ARGUMENT);
    rx.frequency_hz=2741000000u; CHECK(lr2021_iq_dev_configure(&dev,&rx)==LR2021_IQ_ARGUMENT);
    rx.frequency_hz=2740000000u;
    CHECK(!lr2021_iq_dev_configure(&dev,&rx) && sim.path==1 && !dev.errors);
    rx.frequency_hz=433920000; rx.bandwidth_hz=62500;
    CHECK(!lr2021_iq_dev_configure(&dev,&rx) && sim.lora_bw==3 && sim.path==0);
    rx.bandwidth_hz=125000; CHECK(!lr2021_iq_dev_configure(&dev,&rx) && sim.lora_bw==4);
    rx.bandwidth_hz=250000; CHECK(!lr2021_iq_dev_configure(&dev,&rx) && sim.lora_bw==5);
    CHECK(lr2021_iq_rate(250000)==1000000 && lr2021_iq_bandwidth(500000)==125000);
    rx.bandwidth_hz=100000; CHECK(lr2021_iq_dev_configure(&dev,&rx)==LR2021_IQ_ARGUMENT);
    rx.bandwidth_hz=62500; CHECK(!lr2021_iq_dev_configure(&dev,&rx));

    /* 250 ksample/s session: continuous counter, live gain change, restore keeps it. */
    lr2021_iq_result r; counter k={0}; k.stop_after=400;
    lr2021_iq_session s={0,1024,gain,&k,0,0,0,NULL,0,0,0,NULL};
    CHECK(!lr2021_iq_stream_session(&dev.hal,&s,count,&k,&r));
    CHECK(r.stopped_by_sink && r.nominal_rate_hz==250000 && r.gain_changes==1 && !k.gaps);
    CHECK(k.pairs==r.validated_bytes/4 && k.pairs>=399*256 && s.start_us && s.start_us==r.start_us);
    CHECK(sim.step==12 && !sim.boost && dev.rx.gain_step==12 && !dev.rx.boost);
    CHECK(r.max_fifo_level<1024 && !(r.fifo_flags&0x30) && dev.profile.configured);

    /* Tuned session: 1020-byte reads and a flag check per 4 KiB, staged in the
     * caller's buffer; still continuous, with fewer polls per byte. */
    static uint8_t stage[4096+1020];
    memset(&k,0,sizeof(k));
    s=(lr2021_iq_session){50,1024,NULL,NULL,0,1020,4096,stage,sizeof(stage),0,0,NULL};
    CHECK(!lr2021_iq_stream_session(&dev.hal,&s,count,&k,&r) && !k.gaps && k.pairs>10000);
    CHECK(k.blocks<=k.pairs*4/4096+1 && r.validated_bytes==k.pairs*4);
    /* 1 MB/s fills the 1 KiB FIFO in 1 ms, under LR2021_IQ_PREDICT_MIN_US:
     * level_every is ignored and the level is read on every pass, so a radio
     * slower than nominal does not make it over-read. */
    unsigned polls_every=r.polls;
    sim.rate_percent=80; memset(&k,0,sizeof(k)); s.level_every=8;
    CHECK(!lr2021_iq_stream_session(&dev.hal,&s,count,&k,&r) && !k.gaps && k.pairs>8000);
    CHECK(r.polls*2>polls_every && !(r.fifo_flags&0x30) && r.validated_bytes==k.pairs*4);
    sim.rate_percent=0; s.level_every=0;
    s.check_bytes=2048; s.max_read=1024;
    CHECK(lr2021_iq_stream_session(&dev.hal,&s,count,&k,&r)==LR2021_IQ_ARGUMENT);
    s.max_read=1020; s.buffer_size=3000;
    CHECK(lr2021_iq_stream_session(&dev.hal,&s,count,&k,&r)==LR2021_IQ_ARGUMENT);

    /* Bounded session and an injected overflow. */
    rx.bandwidth_hz=31250; CHECK(!lr2021_iq_dev_configure(&dev,&rx));
    memset(&k,0,sizeof(k)); s=(lr2021_iq_session){50,1024,NULL,NULL,0,0,0,NULL,0,0,0,NULL};
    int e=lr2021_iq_stream_session(&dev.hal,&s,count,&k,&r);
    if(e)fprintf(stderr,"e=%d cap=%d rec=%d flags=%x bytes=%zu lvl=%u\n",e,r.capture_error,r.recovery_error,r.fifo_flags,r.bytes,r.max_fifo_level);
    CHECK(!e);
    CHECK(!r.stopped_by_sink && !k.gaps && r.nominal_rate_hz==125000);
    CHECK(k.pairs>5000 && k.pairs<7000);
    memset(&k,0,sizeof(k)); sim.overflow_after=sim.rx_pairs+20000;
    s=(lr2021_iq_session){0,1024,NULL,NULL,0,0,0,NULL,0,0,0,NULL};
    CHECK(lr2021_iq_stream_session(&dev.hal,&s,count,&k,&r)==LR2021_IQ_DATA);
    CHECK((r.fifo_flags&0x10) && !k.gaps && r.validated_bytes/4==k.pairs && dev.profile.configured);
    sim.overflow_after=0;
    CHECK(lr2021_iq_stream_session(&dev.hal,NULL,count,&k,&r)==LR2021_IQ_ARGUMENT);
    s.fifo_capacity=512; CHECK(lr2021_iq_stream_session(&dev.hal,&s,count,&k,&r)==LR2021_IQ_ARGUMENT);

    /* Raw routes: FSK setup, explicit output rate, two-byte pairs. Source 0 at
     * 576000 pairs/s with input code 17, then source 6. */
    lr2021_iq_rx raw={433920000,0,8,0,2,LR2021_IQ_ROUTE_SOURCE0,17,576000};
    CHECK(lr2021_iq_rx_rate(&raw)==576000 && lr2021_iq_rx_pair_bytes(&raw)==2);
    CHECK(!lr2021_iq_dev_configure(&dev,&raw) && sim.packet_type==2 && dev.profile.route==1);
    memset(&k,0,sizeof(k)); s=(lr2021_iq_session){50,1024,NULL,NULL,0,0,0,NULL,0,0,0,NULL};
    uint64_t raw_pairs=0;
    CHECK(!lr2021_iq_stream_session(&dev.hal,&s,iq8_count,&raw_pairs,&r));
    CHECK(r.nominal_rate_hz==576000 && raw_pairs==r.validated_bytes/2 && raw_pairs>25000 && raw_pairs<31000);
    CHECK(sim.route_code==17 && sim.route_rate==576000 && !iq8_gaps); /* route resets with the radio */
    raw.route=LR2021_IQ_ROUTE_SOURCE6; raw.rate_hz=50000;
    CHECK(!lr2021_iq_dev_configure(&dev,&raw));
    raw_pairs=0;
    CHECK(!lr2021_iq_stream_session(&dev.hal,&s,iq8_count,&raw_pairs,&r) && sim.route_rate==50000);
    CHECK(r.nominal_rate_hz==50000 && raw_pairs>2000 && raw_pairs<3000);
    /* Level prediction where the FIFO holds 10 ms or more (source 6 at 50000
     * pairs/s, 10.24 ms): a level read on every third pass only, still
     * continuous. A radio slower than nominal makes predictions over-read: the
     * underflow flag ends the session and the bad block is never published. */
    unsigned raw_polls=r.polls;
    raw_pairs=0; s.level_every=3;
    CHECK(!lr2021_iq_stream_session(&dev.hal,&s,iq8_count,&raw_pairs,&r) && raw_pairs>2000);
    CHECK(r.polls*2<raw_polls && raw_pairs==r.validated_bytes/2);
    sim.rate_percent=80; raw_pairs=0; s.level_every=8;
    CHECK(lr2021_iq_stream_session(&dev.hal,&s,iq8_count,&raw_pairs,&r)==LR2021_IQ_DATA);
    CHECK((r.fifo_flags&0x20) && raw_pairs==r.validated_bytes/2);
    sim.rate_percent=0; s.level_every=0;
    raw.rate_hz=0; CHECK(lr2021_iq_dev_configure(&dev,&raw)==LR2021_IQ_ARGUMENT);
    /* Source 1 runs at the input rate of its code, whatever rate_hz says. */
    CHECK(lr2021_iq_input_rate(33)==800000 && lr2021_iq_input_rate(28)==125000);
    CHECK(lr2021_iq_input_rate(17)==1333333 && lr2021_iq_input_rate(0)==8000000);
    CHECK(lr2021_iq_input_rate(226)==288889 && lr2021_iq_input_rate(64)==7428571);
    raw.route=LR2021_IQ_ROUTE_SOURCE1; raw.input_code=28; raw.rate_hz=0;
    CHECK(lr2021_iq_rx_rate(&raw)==125000 && !lr2021_iq_dev_configure(&dev,&raw));
    raw_pairs=0;
    CHECK(!lr2021_iq_stream_session(&dev.hal,&s,iq8_count,&raw_pairs,&r) && r.nominal_rate_hz==125000);
    CHECK(raw_pairs>5000 && raw_pairs<7000 && sim.route_rate==125000);
    /* Filter codes with d = 1 are refused by the radio: code 4 goes out as
     * code 26 (the same 500 kHz) in 0x0240 and 0x0290; codes 0 and 1 have no
     * equivalent and are refused before touching the radio. */
    CHECK(lr2021_iq_filter_code(4)==26 && lr2021_iq_filter_code(17)==17 && lr2021_iq_filter_code(7)==29);
    CHECK(lr2021_iq_filter_code(0x44)==0x5A && lr2021_iq_filter_code(0)<0 && lr2021_iq_filter_code(65)<0);
    CHECK(lr2021_iq_input_rate(4)==lr2021_iq_input_rate(26) && lr2021_iq_input_rate(0x44)==lr2021_iq_input_rate(0x5A));
    raw.input_code=4;
    CHECK(lr2021_iq_rx_rate(&raw)==500000 && !lr2021_iq_dev_configure(&dev,&raw) && dev.profile.input_code==26);
    raw_pairs=0;
    CHECK(!lr2021_iq_stream_session(&dev.hal,&s,iq8_count,&raw_pairs,&r) && sim.route_code==26);
    CHECK(r.nominal_rate_hz==500000 && raw_pairs>20000 && raw_pairs<28000);
    const uint8_t fsk4[9]={0,0,0x27,0x10,0,4,0,0x13,0x88};
    CHECK(dev.hal.write(dev.hal.context,0x0240,fsk4,9)==LR2021_IQ_DATA);
    raw.input_code=1; CHECK(lr2021_iq_dev_configure(&dev,&raw)==LR2021_IQ_ARGUMENT);
    raw.input_code=28; CHECK(!lr2021_iq_dev_configure(&dev,&raw));
    lr2021_iq_rx raw0b={433920000,62500,0,0,2,LR2021_IQ_ROUTE_RAW0B,0,0};
    CHECK(lr2021_iq_rx_rate(&raw0b)==250000 && lr2021_iq_rx_pair_bytes(&raw0b)==2 && !lr2021_iq_rx_check(&raw0b));
    CHECK(!lr2021_iq_dev_configure(&dev,&raw0b) && !sim.packet_type && sim.lora_bw==3 && dev.profile.route==4);
    raw_pairs=0; iq8_gaps=0;
    CHECK(!lr2021_iq_stream_session(&dev.hal,&s,iq8_count,&raw_pairs,&r) && r.nominal_rate_hz==250000);
    CHECK(raw_pairs>11000 && raw_pairs<14000 && !iq8_gaps && sim.route_code==0xFF && !sim.route_rate);
    raw0b.bandwidth_hz=100000; CHECK(lr2021_iq_rx_check(&raw0b)==LR2021_IQ_ARGUMENT);
    raw.route=LR2021_IQ_ROUTE_SOURCE6; raw.rate_hz=50000;
    /* Legacy streams stay source-2 only. */
    raw.rate_hz=576000; raw.route=1; CHECK(!lr2021_iq_dev_configure(&dev,&raw));
    CHECK(lr2021_iq_stream_checked(&dev.hal,10,iq8_count,&raw_pairs,&r)==LR2021_IQ_STATE);
    CHECK(!lr2021_iq_dev_configure(&dev,&rx));

    /* CalibFE refused below the LF band (the simulator does so for FSK):
     * configured, with the warning flag. Above 150 MHz a refusal still fails,
     * and so does a bus error below it. */
    raw.route=LR2021_IQ_ROUTE_SOURCE0; raw.input_code=17; raw.rate_hz=192000; raw.frequency_hz=100100000;
    CHECK(!lr2021_iq_dev_configure(&dev,&raw) && dev.profile.configured);
    CHECK(dev.errors==(LR2021_IQ_WARN_FE_CAL|LR2021_IQ_ERR_IMG_CAL));
    raw.frequency_hz=433920000; CHECK(!lr2021_iq_dev_configure(&dev,&raw) && !dev.errors);
    lr2021_iq_hal refuse=dev.hal; refuse.write=refuse_cal; refuse_next=dev.hal.write;
    uint16_t cal_errors=0; refuse_code=LR2021_IQ_DATA;
    CHECK(lr2021_iq_configure(&refuse,&raw,&cal_errors)==LR2021_IQ_DATA && !(cal_errors&LR2021_IQ_WARN_FE_CAL));
    raw.frequency_hz=149000000;
    CHECK(!lr2021_iq_configure(&refuse,&raw,&cal_errors) && cal_errors==LR2021_IQ_WARN_FE_CAL);
    refuse_code=LR2021_IQ_IO; CHECK(lr2021_iq_configure(&refuse,&raw,&cal_errors)==LR2021_IQ_IO);
    CHECK(!lr2021_iq_dev_configure(&dev,&rx) && !dev.errors);

    /* TX contract checks. */
    static int8_t iq[2*32767];
    for(unsigned i=0;i<32767;i++){ iq[2*i]=(int8_t)(i%97-48); iq[2*i+1]=(int8_t)(i%31-15); }
    lr2021_iq_tx t={iq,1000,1,9600,433920000,LR2021_IQ_TX_DEFAULT_POWER,0,0,LR2021_IQ_TX_CHECKED};
    CHECK(!lr2021_iq_tx_check(&t));
    t.rate_hz=10000; CHECK(lr2021_iq_tx_check(&t)); t.rate_hz=9600;
    t.pairs=32767; t.rate_hz=125000; CHECK(!lr2021_iq_tx_check(&t));
    t.pairs=32768; CHECK(lr2021_iq_tx_check(&t));
    t.pairs=4321; t.rate_hz=4800; CHECK(lr2021_iq_tx_check(&t)); /* > 900 ms */
    t.pairs=4320; CHECK(!lr2021_iq_tx_check(&t));
    t.pairs=2000; t.repeats=17; CHECK(lr2021_iq_tx_check(&t)); t.repeats=1;
    t.frequency_hz=1000000000u; CHECK(lr2021_iq_tx_check(&t)); t.frequency_hz=915000000;
    t.power_half_db=21; CHECK(lr2021_iq_tx_check(&t)); t.power_half_db=-18;
    /* Default: only hardware limits, the rest reported as untested. */
    t.flags=0; t.rate_hz=10000; t.frequency_hz=2440000000u; t.pa=LR2021_IQ_PA_AUTO;
    t.power_half_db=24; t.repeats=16; t.pairs=2047;
    CHECK(!lr2021_iq_tx_check(&t) && lr2021_iq_tx_pa(&t)==1);
    CHECK(lr2021_iq_tx_untested(&t)==(LR2021_IQ_TX_UNTESTED_RATE|LR2021_IQ_TX_UNTESTED_FREQUENCY|
        LR2021_IQ_TX_UNTESTED_HF_PA|LR2021_IQ_TX_UNTESTED_POWER|LR2021_IQ_TX_UNTESTED_DURATION));
    t.power_half_db=25; CHECK(lr2021_iq_tx_check(&t)); t.power_half_db=0;
    t.pairs=2048; CHECK(lr2021_iq_tx_check(&t)); t.pairs=2047;       /* ROM 16-bit count */
    t.frequency_hz=2741000000u; CHECK(lr2021_iq_tx_check(&t));
    t=(lr2021_iq_tx){iq,32767,1,4800,433920000,-18,0,0,0};
    CHECK(!lr2021_iq_tx_check(&t) && lr2021_iq_tx_untested(&t)==LR2021_IQ_TX_UNTESTED_DURATION);
    t=(lr2021_iq_tx){iq,1000,1,9600,915000000,-18,0,0,LR2021_IQ_TX_CHECKED};
    iq[10]=40; iq[11]=40; CHECK(lr2021_iq_tx_check(&t)); iq[10]=39; iq[11]=39;
    CHECK(!lr2021_iq_tx_check(&t));

    /* Repeated 125 ksample/s burst: the simulator records every sample the
     * TX path consumed; it must equal the buffer repeated exactly. */
    static uint8_t captured[65536];
    sim.tx_capture=captured; sim.tx_capacity=sizeof(captured); sim.tx_captured=0;
    lr2021_iq_tx_result tr;
    t=(lr2021_iq_tx){iq,3001,10,125000,915000000,-18,0,0,0};
    unsigned resets=sim.resets;
    CHECK(!lr2021_iq_transmit(&dev.hal,&board,&t,&tr));
    CHECK(sim.tx_captured==60020 && tr.queued_bytes==60020 && !(tr.tx_flags&0x30));
    for(size_t i=0;i<60020;i++)CHECK(captured[i]==(uint8_t)iq[i%6002]);
    CHECK((tr.irq&(1u<<19)) && tr.final_level==0 && tr.min_level<1024 && tr.refills>0);
    CHECK(sim.resets==resets+1 && dev.profile.configured && sim.packet_type==0 && sim.lora_bw==2);
    CHECK(tr.elapsed_us>=240000 && tr.elapsed_us<300000);

    /* TX FIFO frames carry up to 1020 data bytes. */
    CHECK(dev.hal.write_fifo(dev.hal.context,(const uint8_t *)iq,1021)==LR2021_IQ_ARGUMENT);
    /* 500 ksample/s burst: refills keep up and every byte arrives in order. The
     * simulator's bus runs at 16 MHz; 1 Msample/s needs the board's 26.67 MHz. */
    sim.tx_captured=0;
    t=(lr2021_iq_tx){iq,3001,4,500000,915000000,-18,0,0,0};
    CHECK(!lr2021_iq_tx_untested(&t) && !lr2021_iq_transmit(&dev.hal,&board,&t,&tr));
    CHECK(sim.tx_captured==24008 && tr.queued_bytes==24008 && !(tr.tx_flags&0x30) && (tr.irq&(1u<<19)));
    for(size_t i=0;i<24008;i++)CHECK(captured[i]==(uint8_t)iq[i%6002]);
    /* SIMO flag: same burst with the DC-DC regulator requested. */
    sim.tx_captured=0;
    t=(lr2021_iq_tx){iq,960,1,9600,433920000,-18,0,0,LR2021_IQ_TX_SIMO};
    CHECK(!lr2021_iq_tx_check(&t) && !lr2021_iq_transmit(&dev.hal,NULL,&t,&tr) && sim.tx_captured==1920);
    /* Timed burst waits for the requested device time before SetTx. */
    sim.tx_captured=0;
    uint64_t when=lr2021_sim_now_us(&sim)+200000;
    t=(lr2021_iq_tx){iq,960,1,9600,433920000,-18,when,0,0};
    CHECK(!lr2021_iq_transmit(&dev.hal,NULL,&t,&tr));
    CHECK(tr.started_us>=when && tr.started_us<when+2000 && sim.tx_captured==1920);
    t.start_us=lr2021_sim_now_us(&sim)+20000000u;
    CHECK(lr2021_iq_transmit(&dev.hal,NULL,&t,&tr)==LR2021_IQ_ARGUMENT && !tr.recovery_error);

    /* RX after TX resumes the saved profile. */
    memset(&k,0,sizeof(k)); s=(lr2021_iq_session){20,1024,NULL,NULL,0,0,0,NULL,0,0,0,NULL};
    CHECK(!lr2021_iq_stream_session(&dev.hal,&s,count,&k,&r) && !k.gaps && k.pairs>2000);

    /* Reference correction: a crystal 37.2 ppm slow is programmed 33873 Hz high
     * at 910.525 MHz; the saved and reported frequency stay nominal. */
    int32_t ppb=1;
    CHECK(lr2021_iq_correct_hz(910525000u,-37200)==910558873u && lr2021_iq_correct_hz(915000000u,12345)==914988704u);
    CHECK(lr2021_iq_correct_hz(915000000u,0)==915000000u && lr2021_iq_correct_hz(915000000u,100001)==915000000u);
    CHECK(!lr2021_iq_parse_ppm("-37.2",&ppb) && ppb==-37200 && !lr2021_iq_parse_ppm("+3",&ppb) && ppb==3000);
    CHECK(!lr2021_iq_parse_ppm("0.125",&ppb) && ppb==125 && !lr2021_iq_parse_ppm("-100",&ppb) && ppb==-100000);
    CHECK(!lr2021_iq_parse_ppm(".5",&ppb) && ppb==500 && !lr2021_iq_parse_ppm("12.",&ppb) && ppb==12000);
    CHECK(lr2021_iq_parse_ppm("100.001",&ppb) && lr2021_iq_parse_ppm("1.2345",&ppb) && lr2021_iq_parse_ppm("",&ppb));
    CHECK(lr2021_iq_parse_ppm("-",&ppb) && lr2021_iq_parse_ppm("1e3",&ppb) && lr2021_iq_parse_ppm("1x",&ppb));
    static lr2021_sim xs; static lr2021_iq_dev xd;
    lr2021_sim_init(&xs); xs.reference=LR2021_SIM_REF_XTAL;
    lr2021_iq_bus xbus=lr2021_sim_bus(&xs);
    lr2021_iq_board crystal={.tcxo=0,.tcxo_voltage=7,.tcxo_ticks=32768,.freq_ppb=-37200};
    lr2021_iq_rx lora={910525000,62500,0,0,LR2021_IQ_PATH_AUTO,0,0,0};
    CHECK(!lr2021_iq_dev_open(&xd,&xbus,&crystal,&lora) && xs.freq==910558873u && !xd.errors);
    CHECK(xd.rx.frequency_hz==910525000u && xd.profile.frequency_hz==910525000u && !xd.xtal_fallback);
    CHECK(xs.resets==1 && !xs.tcxo_mode);

    /* TCXO asked for on a crystal module: one more reset, then the crystal. */
    lr2021_sim_init(&xs); xs.reference=LR2021_SIM_REF_XTAL;
    crystal.tcxo=1;
    CHECK(!lr2021_iq_dev_open(&xd,&xbus,&crystal,&lora) && xd.xtal_fallback && !xd.board.tcxo);
    CHECK(xs.resets==2 && !xs.tcxo_mode && !xd.errors && xd.profile.configured);
    CHECK(!xd.hal.reset(xd.hal.context) && xs.resets==3 && !xs.tcxo_mode); /* later resets go straight to it */
    /* A TCXO module keeps TCXO mode with one reset. */
    lr2021_sim_init(&xs); xs.reference=LR2021_SIM_REF_TCXO;
    CHECK(!lr2021_iq_dev_open(&xd,&xbus,&crystal,&lora) && !xd.xtal_fallback && xd.board.tcxo);
    CHECK(xs.resets==1 && xs.tcxo_mode);
    /* Neither starts: back to TCXO as configured. */
    lr2021_sim_init(&xs); xs.reference=LR2021_SIM_REF_NONE;
    lr2021_iq_dev_open(&xd,&xbus,&crystal,&lora);
    CHECK(!xd.xtal_fallback && xd.board.tcxo && xs.resets==3 && xs.tcxo_mode);
    puts("device, session, live gain, TX burst, recovery, clock fallback and ppm tests passed");
    return 0;
}
