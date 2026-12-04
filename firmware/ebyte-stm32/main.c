/* SPDX-License-Identifier: MIT */
#include "stm32f103xb.h"
#include "lr2021_bridge.h"
#include "lr2021_iq_dev.h"
#include <string.h>

#define WINDOW_BYTES 4096u
#define MAX_PROBE_MS 60000u
#define CPU_HZ 64000000u
#define BAUD 115200u
#define REQUEST_MAGIC UINT32_C(0x31425145)   /* EQB1 */
#define REPLY_MAGIC UINT32_C(0x31525145)     /* EQR1 */

enum { IDENTITY=0, PROBE=1, WINDOW=2, BENCH=3 };
typedef struct {
    uint32_t magic, op, frequency_hz, bandwidth_hz, path, duration_ms, spi_hz, crc;
} request;
typedef struct {
    uint32_t magic, op;
    int32_t result;
    uint32_t rom_major, rom_minor, errors, path, spi_hz, rate_hz;
    uint32_t data_len, data_crc, validated_bytes, fifo_peak, fifo_flags, polls;
    uint32_t elapsed_us, max_service_gap_us;
    int32_t capture_error, recovery_error, rssi_half_dbm;
    uint32_t crc;
} reply;

static const char beacon[]="EBYTE-LR2021-RAM/1\n";
static uint32_t last_cycles;
static uint64_t total_cycles;
static lr2021_iq_dev dev;
static uint8_t window[WINDOW_BYTES];
static uint8_t spi_rx[258];
static size_t window_used;

static uint64_t now_us(void *context)
{
    (void)context;
    uint32_t cycles=DWT->CYCCNT;
    total_cycles+=(uint32_t)(cycles-last_cycles);
    last_cycles=cycles;
    return total_cycles/64;
}

static void sleep_us(void *context, unsigned us)
{
    uint64_t start=now_us(context);
    while(now_us(context)-start<us) {}
}

static void gpio_config(GPIO_TypeDef *gpio, unsigned pin, unsigned config)
{
    volatile uint32_t *reg=pin<8 ? &gpio->CRL : &gpio->CRH;
    unsigned shift=(pin%8)*4;
    *reg=(*reg & ~(15u<<shift)) | (config<<shift);
}

static void init(void)
{
    /* The board has an 8 MHz HSE. Use a 64 MHz system clock for 8/16 MHz SPI. */
    CoreDebug->DEMCR|=CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CYCCNT=0;
    DWT->CTRL|=DWT_CTRL_CYCCNTENA_Msk;
    /* Start from HSI even when a system bootloader previously set the clocks. */
    SysTick->CTRL=0;
    RCC->CR|=RCC_CR_HSION;
    while(!(RCC->CR&RCC_CR_HSIRDY)) {}
    RCC->CFGR&=~RCC_CFGR_SW;
    while(RCC->CFGR&RCC_CFGR_SWS) {}
    RCC->CR&=~RCC_CR_PLLON;
    while(RCC->CR&RCC_CR_PLLRDY) {}
    RCC->CR|=RCC_CR_HSEON;
    uint32_t start=DWT->CYCCNT;
    while(!(RCC->CR&RCC_CR_HSERDY) && DWT->CYCCNT-start<800000u) {}
    bool hse=(RCC->CR&RCC_CR_HSERDY)!=0;
    FLASH->ACR=FLASH_ACR_LATENCY_2;
    RCC->CFGR=RCC_CFGR_PPRE1_DIV2 |
        (hse ? RCC_CFGR_PLLSRC | RCC_CFGR_PLLMULL8 : RCC_CFGR_PLLMULL16);
    RCC->CR|=RCC_CR_PLLON;
    while(!(RCC->CR&RCC_CR_PLLRDY)) {}
    RCC->CFGR|=RCC_CFGR_SW_PLL;
    while((RCC->CFGR&RCC_CFGR_SWS)!=RCC_CFGR_SWS_PLL) {}

    RCC->APB2ENR|=RCC_APB2ENR_IOPAEN | RCC_APB2ENR_IOPBEN |
        RCC_APB2ENR_SPI1EN | RCC_APB2ENR_USART1EN;
    RCC->AHBENR|=RCC_AHBENR_DMA1EN;
    (void)RCC->APB2ENR;
    GPIOA->BSRR=1u<<4;
    GPIOB->BSRR=1u;
    gpio_config(GPIOA,3,4);  /* BUSY, floating input */
    gpio_config(GPIOA,4,3);  /* NSS, 50 MHz push-pull */
    gpio_config(GPIOA,5,11); /* SPI SCK, 50 MHz alternate push-pull */
    gpio_config(GPIOA,6,4);  /* SPI MISO */
    gpio_config(GPIOA,7,11); /* SPI MOSI */
    gpio_config(GPIOB,0,3);  /* radio NRESET, active low */
    gpio_config(GPIOA,9,11); /* USART1 TX */
    gpio_config(GPIOA,10,4); /* USART1 RX */
    USART1->BRR=(CPU_HZ+BAUD/2)/BAUD;
    USART1->CR1=USART_CR1_UE | USART_CR1_TE | USART_CR1_RE;
}

static void set_spi(uint32_t hz)
{
    SPI1->CR1=0;
    SPI1->CR1=SPI_CR1_MSTR | SPI_CR1_SSM | SPI_CR1_SSI |
        (hz==16000000u ? SPI_CR1_BR_0 : SPI_CR1_BR_1) | SPI_CR1_SPE;
}

static int spi_transfer(void *context, uint8_t *data, size_t size)
{
    (void)context;
    if(!size || size>sizeof(spi_rx))return -1;
    DMA1->IFCR=DMA_IFCR_CGIF2 | DMA_IFCR_CGIF3;
    DMA1_Channel2->CPAR=(uintptr_t)&SPI1->DR;
    DMA1_Channel2->CMAR=(uintptr_t)spi_rx;
    DMA1_Channel2->CNDTR=size;
    DMA1_Channel3->CPAR=(uintptr_t)&SPI1->DR;
    DMA1_Channel3->CMAR=(uintptr_t)data;
    DMA1_Channel3->CNDTR=size;
    DMA1_Channel2->CCR=DMA_CCR_MINC | DMA_CCR_PL_1;
    DMA1_Channel3->CCR=DMA_CCR_MINC | DMA_CCR_DIR;
    GPIOA->BRR=1u<<4;
    SPI1->CR2=SPI_CR2_RXDMAEN | SPI_CR2_TXDMAEN;
    DMA1_Channel2->CCR|=DMA_CCR_EN;
    DMA1_Channel3->CCR|=DMA_CCR_EN;
    uint32_t start=DWT->CYCCNT;
    bool complete=false;
    do {
        uint32_t flags=DMA1->ISR;
        if(flags&(DMA_ISR_TEIF2 | DMA_ISR_TEIF3))break;
        complete=(flags&DMA_ISR_TCIF2) && !(SPI1->SR&SPI_SR_BSY);
    } while(!complete && (uint32_t)(DWT->CYCCNT-start)<CPU_HZ/500);
    SPI1->CR2=0;
    DMA1_Channel3->CCR=0;
    DMA1_Channel2->CCR=0;
    GPIOA->BSRR=1u<<4;
    if(!complete) {
        /* Recover the SPI engine and clear an overrun before a retry. */
        uint32_t config=SPI1->CR1;
        RCC->APB2RSTR|=RCC_APB2RSTR_SPI1RST;
        RCC->APB2RSTR&=~RCC_APB2RSTR_SPI1RST;
        SPI1->CR1=config;
        return -1;
    }
    memcpy(data,spi_rx,size);
    return 0;
}

static int radio_busy(void *context)
{
    (void)context;
    return (GPIOA->IDR>>3)&1u;
}

static int radio_reset(void *context, bool asserted)
{
    (void)context;
    if(asserted)GPIOB->BRR=1u;
    else GPIOB->BSRR=1u;
    return 0;
}

static void serial_write(const void *data, size_t size)
{
    const uint8_t *bytes=data;
    for(size_t i=0;i<size;i++){
        while(!(USART1->SR&USART_SR_TXE)) {}
        USART1->DR=bytes[i];
    }
}

static bool copy_samples(void *context, const uint8_t *samples, size_t size, uint64_t first)
{
    (void)context;
    if(first!=window_used/4 || size>sizeof(window)-window_used)return false;
    memcpy(window+window_used,samples,size);
    window_used+=size;
    return true;
}

static bool count_samples(void *context, const uint8_t *samples, size_t size, uint64_t first)
{
    (void)context;
    (void)samples;
    (void)size;
    (void)first;
    return true;
}

static uint16_t radio_errors(void)
{
    uint8_t flags[2];
    if(dev.hal.read(dev.hal.context,0x0110,flags,sizeof(flags)))return UINT16_MAX;
    return (uint16_t)((flags[0]<<8)|flags[1]);
}

static int probe_frequency(uint32_t frequency, reply *out)
{
    const lr2021_iq_hal *hal=&dev.hal;
    void *ctx=hal->context;
    uint32_t cell=(frequency/4000000u)|(out->path?0x8000u:0);
    const uint8_t calibration[]={cell>>8,cell,0,0,0,0};
    const uint8_t freq[]={frequency>>24,frequency>>16,frequency>>8,frequency};
    const uint8_t path[]={out->path,0};
    int status=hal->write(ctx,0x0111,NULL,0);
    if(!status)status=hal->write(ctx,0x0123,calibration,sizeof(calibration));
    if(!status)status=hal->write(ctx,0x0200,freq,sizeof(freq));
    if(!status)status=hal->write(ctx,0x0201,path,sizeof(path));
    if(!status)status=hal->receive(ctx);
    if(!status)sleep_us(NULL,25000);
    out->errors=radio_errors();
    if(!status && (out->errors&~LR2021_IQ_ERR_IMG_CAL))status=LR2021_IQ_DATA;
    uint8_t rssi[2];
    if(!status)status=hal->read(ctx,0x020B,rssi,sizeof(rssi));
    if(!status)out->rssi_half_dbm=-(2*(int32_t)rssi[0]+(rssi[1]&1));
    int standby=hal->standby(ctx);
    if(standby){
        radio_reset(NULL,true);
        out->recovery_error=standby;
    }
    return status?status:standby;
}

static void run(const request *in)
{
    reply out={.magic=REPLY_MAGIC,.op=in->op,.result=LR2021_IQ_ARGUMENT,
               .errors=UINT16_MAX,.rssi_half_dbm=INT32_MIN};
    bool frequency_ok=in->frequency_hz>=80000000u && in->frequency_hz<=2800000000u;
    bool wide=in->frequency_hz<LR2021_IQ_MIN_HZ || in->frequency_hz>LR2021_IQ_MAX_HZ;
    unsigned max_window=in->bandwidth_hz==62500u?3:7;
    bool timing_ok=in->op<=PROBE ||
        (in->duration_ms>=1 && in->duration_ms<=(in->op==WINDOW?max_window:MAX_PROBE_MS));
    if(in->op<=BENCH && frequency_ok && (!wide || in->op==PROBE) &&
        timing_ok && in->path<=LR2021_IQ_PATH_AUTO &&
        (in->bandwidth_hz==31250u || in->bandwidth_hz==62500u) &&
        (in->spi_hz==8000000u || in->spi_hz==16000000u)) {
        set_spi(in->spi_hz);
        out.spi_hz=in->spi_hz;
        out.path=lr2021_iq_path(in->frequency_hz,in->path);
        const lr2021_iq_bus bus={.transfer=spi_transfer,.busy=radio_busy,.reset=radio_reset,
            .now_us=now_us,.sleep_us=sleep_us};
        const lr2021_iq_board board={.tcxo=1,.tcxo_voltage=3,.tcxo_ticks=64000};
        const lr2021_iq_rx rx={.frequency_hz=in->op<=PROBE?915000000u:in->frequency_hz,
            .bandwidth_hz=in->bandwidth_hz,.gain_step=12,.path=in->op<=PROBE?0:out.path};
        out.result=lr2021_iq_dev_open(&dev,&bus,&board,&rx);
        out.rom_major=dev.profile.fw_major;
        out.rom_minor=dev.profile.fw_minor;
        out.errors=radio_errors();
        if(!out.result && in->op==PROBE)out.result=probe_frequency(in->frequency_hz,&out);
        if(!out.result && in->op>=WINDOW) {
            uint32_t setup_errors=out.errors;
            lr2021_iq_result result={0};
            lr2021_iq_session session={.duration_ms=in->duration_ms,.fifo_capacity=1024};
            window_used=0;
            out.result=lr2021_iq_stream_session(&dev.hal,&session,
                in->op==WINDOW?copy_samples:count_samples,NULL,&result);
            out.errors=setup_errors;
            out.capture_error=result.capture_error;
            out.recovery_error=result.recovery_error;
            out.rate_hz=result.nominal_rate_hz;
            out.validated_bytes=result.validated_bytes;
            out.fifo_peak=result.max_fifo_level;
            out.fifo_flags=result.fifo_flags;
            out.polls=result.polls;
            out.elapsed_us=result.elapsed_us;
            out.max_service_gap_us=result.max_service_gap_us;
            if(!out.result && result.stopped_by_sink)out.result=LR2021_IQ_DATA;
            if(!out.result && in->op==WINDOW) {
                out.data_len=window_used;
                out.data_crc=lr2021_bridge_crc32(0,window,window_used);
            }
        }
    }
    out.crc=lr2021_bridge_crc32(0,(const uint8_t *)&out,offsetof(reply,crc));
    serial_write(&out,sizeof(out));
    serial_write(window,out.data_len);
}

_Static_assert(sizeof(request)==32 && sizeof(reply)==84,"Bench wire layout");

static void main_loop(void)
{
    request in;
    uint8_t *bytes=(uint8_t *)&in;
    const uint8_t magic[]={'E','Q','B','1'};
    size_t used=0;
    uint64_t last_beacon=now_us(NULL),last_byte=last_beacon;
    serial_write(beacon,sizeof(beacon)-1);
    for(;;){
        uint64_t now=now_us(NULL);
        if(used && now-last_byte>=250000)used=0;
        uint32_t flags=USART1->SR;
        if(flags&(USART_SR_RXNE | USART_SR_ORE | USART_SR_FE | USART_SR_NE)){
            uint8_t byte=(uint8_t)USART1->DR;
            last_byte=now;
            if(flags&(USART_SR_ORE | USART_SR_FE | USART_SR_NE))used=0;
            else if(used<sizeof(magic) && byte!=magic[used]){
                used=byte==magic[0]?1:0;
                if(used)bytes[0]=byte;
            } else {
                bytes[used++]=byte;
                if(used==sizeof(in)){
                    used=0;
                    if(in.magic==REQUEST_MAGIC &&
                        lr2021_bridge_crc32(0,bytes,offsetof(request,crc))==in.crc)run(&in);
                    last_beacon=now_us(NULL);
                }
            }
        }
        if(!used && now>=last_beacon && now-last_beacon>=500000){
            serial_write(beacon,sizeof(beacon)-1);
            last_beacon=now;
        }
    }
}

extern uint32_t _bss_start, _bss_end;
__attribute__((noreturn,used)) void start(void)
{
    for(uint32_t *p=&_bss_start;p<&_bss_end;p++)*p=0;
    init();
    main_loop();
    __builtin_unreachable();
}

__attribute__((naked,noreturn,section(".text.startup.reset"))) void reset_handler(void)
{
    __asm volatile ("cpsid i\nldr r0, =0x20005000\nmsr msp, r0\nb start");
}
