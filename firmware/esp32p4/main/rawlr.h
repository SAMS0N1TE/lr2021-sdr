/* Raw LR2021 frames for packet and TX sessions (see the trap note inside). */
#pragma once
#include "radio.h"
#include <string.h>
#include "esp_timer.h"
/* Raw frames for use while the chip receives or transmits: the library's
 * status check refuses replies taken in RX/TX or with an IRQ pending, which is
 * the normal state of a packet session. These only wait for BUSY. */
static inline int raw_ready(lr2021_iq_dev *d)
{
    const uint64_t end=esp_timer_get_time()+20000;
    for(;;) {
        const int b=d->bus.busy(d->bus.context);
        if(b<0) return LR2021_IQ_IO;
        if(!b) return 0;
        if(esp_timer_get_time()>=end) return LR2021_IQ_TIMEOUT;
    }
}
static inline int raw_cmd(lr2021_iq_dev *d,uint16_t op,const uint8_t *a,size_t n)
{
    uint8_t b[18]={(uint8_t)(op>>8),(uint8_t)op};
    if(n>16) return LR2021_IQ_ARGUMENT;
    if(n) memcpy(b+2,a,n);
    int e=raw_ready(d);
    return e?e:(d->bus.transfer(d->bus.context,b,n+2)?LR2021_IQ_IO:0);
}
static inline int raw_read(lr2021_iq_dev *d,uint16_t op,uint8_t *out,size_t m)
{
    uint8_t b[20]={(uint8_t)(op>>8),(uint8_t)op};
    if(m>16) return LR2021_IQ_ARGUMENT;
    int e=raw_ready(d);
    if(!e) e=d->bus.transfer(d->bus.context,b,2)?LR2021_IQ_IO:0;
    if(!e) e=raw_ready(d);
    if(e) return e;
    memset(b,0,m+2);
    if(d->bus.transfer(d->bus.context,b,m+2)) return LR2021_IQ_IO;
    memcpy(out,b+2,m);
    return 0;
}
/* Direct FIFO read (0x0001) or write (0x0002) in one frame. */
static inline int raw_fifo(lr2021_iq_dev *d,bool write,uint8_t *data,size_t n)
{
    static uint8_t b[2][1022];
    uint8_t *f=b[write];
    if(!n || n>1020) return LR2021_IQ_ARGUMENT;
    f[0]=0; f[1]=write?2:1;
    if(write) memcpy(f+2,data,n); else memset(f+2,0,n);
    int e=raw_ready(d);
    if(!e) e=d->bus.transfer(d->bus.context,f,n+2)?LR2021_IQ_IO:0;
    if(!e && !write) memcpy(data,f+2,n);
    return e;
}
