/* Wiring self-test for a radio wired to plain GPIOs (no XL9535).
 * Runs before the SPI driver owns the pins. Every wire is read with the
 * internal pull-up and then the pull-down: a wire that follows the pull has
 * nothing driving it, a wire that ignores it is driven by the other side.
 * Then the radio is reset and read with a slow bit-banged GetVersion that
 * does not depend on the SPI driver. */
#include "wiring.h"
#include <stdio.h>
#include "driver/gpio.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"

enum { W_FLOAT, W_LOW, W_HIGH, W_ODD };
static const char *const names[] = {"nothing on it (floating)", "held LOW", "held HIGH", "odd"};

static int sense(int pin)
{
    gpio_set_direction(pin, GPIO_MODE_INPUT);
    gpio_set_pull_mode(pin, GPIO_PULLUP_ONLY);
    esp_rom_delay_us(400);
    const int up = gpio_get_level(pin);
    gpio_set_pull_mode(pin, GPIO_PULLDOWN_ONLY);
    esp_rom_delay_us(400);
    const int down = gpio_get_level(pin);
    gpio_set_pull_mode(pin, GPIO_FLOATING);
    if(up && !down) return W_FLOAT;
    if(!up && !down) return W_LOW;
    if(up && down) return W_HIGH;
    return W_ODD;
}

static int sclk, mosi, miso, cs;
static uint8_t bang(uint8_t out)
{
    uint8_t in = 0;
    for(int i = 7; i >= 0; i--) {
        gpio_set_level(mosi, (out >> i) & 1);
        esp_rom_delay_us(5);
        gpio_set_level(sclk, 1);
        in = (uint8_t)(in << 1 | gpio_get_level(miso));
        esp_rom_delay_us(5);
        gpio_set_level(sclk, 0);
    }
    return in;
}
static bool wait_busy_low(int busy, int64_t us)
{
    const int64_t end = esp_timer_get_time() + us;
    while(gpio_get_level(busy)) if(esp_timer_get_time() > end) return false;
    return true;
}

int wiring_probe(const board_profile *p)
{
    if(p->xl9535) { puts("wiring: this board resets through the XL9535; test skipped"); return 0; }
    const int pins[] = {p->reset, p->busy, p->miso, p->sclk, p->mosi, p->cs};
    const char *const label[] = {"RESET", "BUSY ", "MISO ", "SCK  ", "MOSI ", "NSS  "};
    int s[6];
    sclk = p->sclk; mosi = p->mosi; miso = p->miso; cs = p->cs;
    puts("---- wiring test (nothing driven by the P4 yet) ----");
    for(int i = 0; i < 6; i++) {
        gpio_reset_pin(pins[i]);
        s[i] = sense(pins[i]);
        printf("wiring: %s GPIO%-2d %s\n", label[i], pins[i], names[s[i]]);
    }
    const bool stm32 = s[3] != W_FLOAT || s[4] != W_FLOAT || s[5] != W_FLOAT;
    if(stm32)
        puts("wiring: SCK/MOSI/NSS are driven by something else -> the Ebyte STM32 is running. Hold (or clip) its RST button.");
    if(s[1] == W_FLOAT)
        puts("wiring: BUSY has nothing on it -> this wire is not on the radio's BUSY pin, or the radio has no power.");

    /* Drive the bus idle: NSS high, SCK and MOSI low. */
    gpio_set_direction(cs, GPIO_MODE_OUTPUT); gpio_set_level(cs, 1);
    gpio_set_direction(sclk, GPIO_MODE_OUTPUT); gpio_set_level(sclk, 0);
    gpio_set_direction(mosi, GPIO_MODE_OUTPUT); gpio_set_level(mosi, 0);
    gpio_set_direction(miso, GPIO_MODE_INPUT);
    gpio_set_direction(p->busy, GPIO_MODE_INPUT);

    /* Reset with the weakest drive, reading the wire back while driving it. */
    const int reset_on = p->reset_high ? 1 : 0;
    gpio_set_drive_capability(p->reset, GPIO_DRIVE_CAP_0);
    gpio_set_level(p->reset, !reset_on);
    gpio_set_direction(p->reset, GPIO_MODE_INPUT_OUTPUT);
    gpio_set_level(p->reset, reset_on);
    esp_rom_delay_us(2000);
    const int reset_read = gpio_get_level(p->reset);
    const int busy_in_reset = gpio_get_level(p->busy);
    gpio_set_level(p->reset, !reset_on);
    gpio_set_drive_capability(p->reset, GPIO_DRIVE_CAP_2);
    if(reset_read != reset_on)
        puts(stm32 ? "wiring: RESET would not go low -> the running STM32 is holding it high."
                   : "wiring: RESET would not go low -> that wire is on a 3.3 V pin (wrong column or row), not NRST.");
    int64_t t0 = esp_timer_get_time(), high_from = -1, low_at = -1;
    while(esp_timer_get_time() - t0 < 300000) {
        const int b = gpio_get_level(p->busy);
        const int64_t t = esp_timer_get_time() - t0;
        if(b && high_from < 0) high_from = t;
        if(!b && high_from >= 0) { low_at = t; break; }
        if(!b && high_from < 0 && t > 50000) break;
    }
    printf("wiring: BUSY during reset %d; after release %s", busy_in_reset,
        high_from < 0 ? "stayed low" : "went high");
    if(low_at >= 0) printf(", back low after %lld us\n", (long long)low_at);
    else puts(high_from >= 0 ? " and stayed high" : "");
    if(!busy_in_reset && high_from < 0)
        puts("wiring: BUSY never moved when the radio was reset -> BUSY or RESET is on the wrong pin.");

    /* MISO must be driven while NSS is low. */
    gpio_set_level(cs, 0);
    esp_rom_delay_us(50);
    const int miso_selected = sense(miso);
    gpio_set_level(cs, 1);
    gpio_set_direction(miso, GPIO_MODE_INPUT);
    printf("wiring: MISO with NSS low: %s%s\n", names[miso_selected],
        miso_selected == W_FLOAT ? " -> the radio is not answering on this wire" : "");

    /* Slow bit-banged GetVersion (0x0101). */
    uint8_t cmd[2], rsp[4];
    if(!wait_busy_low(p->busy, 200000)) puts("wiring: BUSY stuck high before GetVersion");
    gpio_set_level(cs, 0); esp_rom_delay_us(10);
    cmd[0] = bang(0x01); cmd[1] = bang(0x01);
    gpio_set_level(cs, 1);
    if(!wait_busy_low(p->busy, 200000)) puts("wiring: BUSY stuck high after GetVersion");
    gpio_set_level(cs, 0); esp_rom_delay_us(10);
    for(int i = 0; i < 4; i++) rsp[i] = bang(0);
    gpio_set_level(cs, 1);
    printf("wiring: bit-bang GetVersion status %02X %02X reply %02X %02X %02X %02X\n",
        cmd[0], cmd[1], rsp[0], rsp[1], rsp[2], rsp[3]);
    const bool ok = rsp[2] == 1;
    if(ok) printf("wiring: LR2021 answered, ROM %u.%u\n", rsp[2], rsp[3]);
    else if((rsp[0] | rsp[1] | rsp[2] | rsp[3] | cmd[0] | cmd[1]) == 0)
        puts("wiring: all zeros -> MISO is not connected to the radio (check the MISO wire and its column).");
    else if((rsp[0] & rsp[1] & rsp[2] & rsp[3] & cmd[0] & cmd[1]) == 0xFF)
        puts("wiring: all ones -> MISO floats high; the radio is not selected (check NSS) or not powered.");
    else puts("wiring: the radio answered with something unexpected; check SCK and MOSI.");

    for(int i = 0; i < 6; i++) gpio_set_pull_mode(pins[i], GPIO_FLOATING);
    gpio_set_direction(p->reset, GPIO_MODE_OUTPUT);
    gpio_set_level(p->reset, !reset_on);
    puts("---- end of wiring test ----");
    return ok ? 0 : 1;
}

void wiring_scan(void)
{
    /* Skips the C6 SDIO link (14-19, 54), USB (24, 25) and the console (37, 38). */
    puts("---- GPIO scan: pins something else is driving ----");
    int n = 0;
    for(int pin = 0; pin <= 54; pin++) {
        if((pin >= 14 && pin <= 19) || pin == 24 || pin == 25 || pin == 37 || pin == 38 || pin == 54) continue;
        if(!GPIO_IS_VALID_GPIO(pin)) continue;
        gpio_reset_pin(pin);
        const int st = sense(pin);
        if(st != W_FLOAT) { printf("scan: GPIO%-2d %s\n", pin, names[st]); n++; }
    }
    printf("scan: %d driven pins\n---- end of scan ----\n", n);
}
