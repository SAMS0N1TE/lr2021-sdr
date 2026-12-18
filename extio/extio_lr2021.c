/* SPDX-License-Identifier: MIT */
/* ExtIO_LR2021.dll: the LR2021 as a receiver in HDSDR (and other ExtIO hosts).
 *
 * Talks to the bridge firmware through the host client (include/lr2021_host.h)
 * and hands HDSDR 16-bit I/Q (exthwUSBdata16) at 125000 or 250000 samples/s.
 * Receive only.
 *
 * Device: ExtIO_LR2021.ini next to the DLL may hold
 *     [LR2021]
 *     device=serial=COM5,format=cs12
 * (any key=value list the host client takes: serial=, host=, format=, ...).
 * Without it, the first USB serial port with an ESP32 USB Serial/JTAG ID
 * (303A:1001) or TinyUSB ID (303A:4001) is used, with format=cs12: the
 * ESP32-S3's USB carries 250000 pairs/s only in 12-bit packing.
 *
 * Gain: MGC levels 1..20 (1..13 gain step, 14..20 step 13 with boost 1..7;
 * default 13), or the chip AGC from the AGC list. Build: build.bat (MSVC x86). */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <setupapi.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "lr2021_host.h"

#define EXTIO_API(type) __declspec(dllexport) type __stdcall
#define BLOCK 2048                      /* pairs per callback, a multiple of 512 */
enum { exthwUSBdata16 = 3 };
enum { extHw_Changed_SampleRate = 100, extHw_Changed_LO = 101, extHw_Changed_ATT = 125 };
typedef void (*extio_callback)(int cnt, int status, float iq_offset, void *iq);

static const double rates[] = {125000.0, 250000.0};
#define MIN_HZ 100000000L
#define MAX_HZ 2140000000L               /* a long holds 2.147 GHz; the LF/HF paths cover this */

static extio_callback callback;
static lr2021_host *host;
static HANDLE thread, wake_event;
static CRITICAL_SECTION lock;
static volatile LONG running, quit, dirty;
static long lo_hz = 433920000;
static int rate_idx = 1, level = 13, agc;      /* agc: 0 manual, 1 chip AGC */
static char device_args[512], last_error[256];
static int16_t block[BLOCK * 2];

static void log_line(const char *fmt, ...)
{
    char path[MAX_PATH], line[512];
    va_list ap; va_start(ap, fmt); vsnprintf(line, sizeof(line), fmt, ap); va_end(ap);
    DWORD n = GetTempPathA(sizeof(path), path);
    if(!n || n > sizeof(path) - 32) return;
    strcat(path, "ExtIO_LR2021.log");
    FILE *f = fopen(path, "a");
    if(!f) return;
    SYSTEMTIME t; GetLocalTime(&t);
    fprintf(f, "%02u:%02u:%02u.%03u %s\n", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, line);
    fclose(f);
}

static void gain_of(uint8_t *step, uint8_t *boost)
{
    if(agc) { *step = 0; *boost = 0; return; }
    *step = (uint8_t)(level <= 13 ? level : 13);
    *boost = (uint8_t)(level <= 13 ? 0 : level - 13);
}

/* ------------------------------------------------------- device discovery */
static bool find_port(char *out, size_t n)
{
    static const GUID ports = {0x4d36e978, 0xe325, 0x11ce, {0xbf, 0xc1, 0x08, 0x00, 0x2b, 0xe1, 0x03, 0x18}};
    HDEVINFO set = SetupDiGetClassDevsA(&ports, NULL, NULL, DIGCF_PRESENT);
    if(set == INVALID_HANDLE_VALUE) return false;
    bool found = false;
    SP_DEVINFO_DATA d = {sizeof(d)};
    for(DWORD i = 0; !found && SetupDiEnumDeviceInfo(set, i, &d); i++) {
        char id[512] = {0};
        if(!SetupDiGetDeviceInstanceIdA(set, &d, id, sizeof(id), NULL)) continue;
        _strupr(id);
        if(!strstr(id, "VID_303A&PID_1001") && !strstr(id, "VID_303A&PID_4001")) continue;
        HKEY k = SetupDiOpenDevRegKey(set, &d, DICS_FLAG_GLOBAL, 0, DIREG_DEV, KEY_READ);
        if(k == INVALID_HANDLE_VALUE) continue;
        char name[64] = {0}; DWORD sz = sizeof(name) - 1, type = 0;
        if(!RegQueryValueExA(k, "PortName", NULL, &type, (BYTE *)name, &sz) && !strncmp(name, "COM", 3)) {
            snprintf(out, n, "%s", name); found = true;
        }
        RegCloseKey(k);
    }
    SetupDiDestroyDeviceInfoList(set);
    return found;
}
static void load_device_args(void)
{
    char ini[MAX_PATH]; HMODULE self = NULL;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       (LPCSTR)&load_device_args, &self);
    GetModuleFileNameA(self, ini, sizeof(ini));
    char *dot = strrchr(ini, '.');
    if(dot) strcpy(dot, ".ini");
    device_args[0] = 0;
    GetPrivateProfileStringA("LR2021", "device", "", device_args, sizeof(device_args), ini);
    if(device_args[0]) return;
    char port[64];
    if(find_port(port, sizeof(port))) snprintf(device_args, sizeof(device_args), "serial=%s,format=cs12", port);
}
static int parse_args(lr2021_host_args *a, const char *text)
{
    lr2021_host_args_init(a);
    char buf[512]; snprintf(buf, sizeof(buf), "%s", text);
    for(char *tok = strtok(buf, ","); tok; tok = strtok(NULL, ",")) {
        char *eq = strchr(tok, '=');
        if(!eq) return -1;
        *eq = 0;
        if(lr2021_host_args_set(a, tok, eq + 1) < 0) return -1;
    }
    return 0;
}

/* ------------------------------------------------------- stream thread */
static int configure(void)
{
    uint8_t step, boost; gain_of(&step, &boost);
    lr2021_bridge_rx rx = {(uint32_t)lo_hz, (uint32_t)(rates[rate_idx] / 4), step, boost, 2, 0, 0, 0};
    lr2021_bridge_rx_ack ack = {0};
    int e = lr2021_host_set_rx(host, &rx, &ack);
    log_line("set_rx %ld Hz %u/s step %u boost %u: %d (radio errors %04x)", lo_hz,
             (unsigned)rates[rate_idx], step, boost, e, ack.radio_errors);
    return e;
}
static DWORD WINAPI stream(LPVOID arg)
{
    (void)arg;
    bool streaming = false;
    uint8_t have_step = 0xFF, have_boost = 0xFF;
    long have_lo = -1; int have_rate = -1;
    size_t fill = 0;
    while(!quit) {
        if(InterlockedExchange(&dirty, 0) || !streaming) {
            EnterCriticalSection(&lock);
            long want_lo = lo_hz; int want_rate = rate_idx;
            uint8_t step, boost; gain_of(&step, &boost);
            LeaveCriticalSection(&lock);
            if(streaming && want_lo == have_lo && want_rate == have_rate && boost == have_boost && step) {
                if(step != have_step) {
                    int e = lr2021_host_set_gain(host, step, boost);
                    log_line("live gain step %u: %d", step, e);
                    have_step = step;
                }
            } else if(!streaming || want_lo != have_lo || want_rate != have_rate || step != have_step ||
                      boost != have_boost) {
                if(streaming) { lr2021_host_rx_stop(host, NULL); streaming = false; }
                int e = configure();
                if(!e) e = lr2021_host_rx_start(host, 0);
                if(e) {
                    snprintf(last_error, sizeof(last_error), "start failed: %s", lr2021_host_strerror(e));
                    log_line("%s", last_error);
                    if(e == LR2021_HOST_ELINK) break;
                    WaitForSingleObject(wake_event, 500);
                    continue;
                }
                streaming = true; fill = 0;
                have_lo = want_lo; have_rate = want_rate; have_step = step; have_boost = boost;
            }
        }
        lr2021_host_rx_meta meta;
        long n = lr2021_host_rx_read(host, block + fill * 2, BLOCK - fill, 50000, &meta);
        if(n < 0) {
            log_line("rx_read: %s", lr2021_host_strerror((int)n));
            if(n == LR2021_HOST_ELINK) break;
            streaming = false;
            continue;
        }
        if(meta.ended && !n) { streaming = false; continue; }
        fill += (size_t)n;
        if(fill == BLOCK) {
            if(callback) callback(BLOCK, 0, 0.0f, block);
            fill = 0;
        }
    }
    if(streaming) lr2021_host_rx_stop(host, NULL);
    InterlockedExchange(&running, 0);
    return 0;
}
static void kick(void) { InterlockedExchange(&dirty, 1); if(wake_event) SetEvent(wake_event); }

/* ------------------------------------------------------- ExtIO exports */
/* HDSDR calls some exports before InitHW (ExtIoSetSetting(-1, NULL) when it has
 * no saved settings, for one), so the lock exists from load, and every export
 * takes NULL pointers and out-of-range indexes without touching them: the CRT
 * turns a NULL into atoi/sprintf into a fail-fast that kills the host. */
BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID reserved)
{
    (void)inst; (void)reserved;
    if(reason == DLL_PROCESS_ATTACH) InitializeCriticalSection(&lock);
    return TRUE;
}
EXTIO_API(bool) InitHW(char *name, char *model, int *type)
{
    /* Short strings: hosts give these buffers 16 bytes or so. */
    if(name) strcpy(name, "LR2021");
    if(model) strcpy(model, "LR2021 bridge");
    if(type) *type = exthwUSBdata16;
    load_device_args();
    log_line("InitHW: device %s", device_args[0] ? device_args : "(none found)");
    return true;
}
EXTIO_API(bool) OpenHW(void)
{
    if(host) return true;
    load_device_args();
    if(!device_args[0]) {
        MessageBoxA(NULL, "No LR2021 bridge found: no USB serial port with ID 303A:1001.\n"
                    "Plug in the board, or name it in ExtIO_LR2021.ini:\n[LR2021]\ndevice=serial=COM5,format=cs12",
                    "ExtIO LR2021", MB_OK | MB_ICONWARNING);
        return false;
    }
    lr2021_host_args a;
    if(parse_args(&a, device_args)) {
        MessageBoxA(NULL, device_args, "ExtIO LR2021: bad device arguments", MB_OK | MB_ICONWARNING);
        return false;
    }
    if(a.serial[0] && !a.boot_ms) a.boot_ms = 0;   /* USB Serial/JTAG: opening does not reset */
    char err[256] = {0};
    host = lr2021_host_open(&a, err, sizeof(err));
    if(!host) {
        char msg[512]; snprintf(msg, sizeof(msg), "Cannot open %s:\n%s", device_args, err);
        log_line("%s", msg);
        MessageBoxA(NULL, msg, "ExtIO LR2021", MB_OK | MB_ICONWARNING);
        return false;
    }
    const lr2021_bridge_hello *h = lr2021_host_hello(host);
    log_line("open %s: %.32s (%.32s) ROM %u.%u", device_args, h->name, h->id, h->rom_major, h->rom_minor);
    return true;
}
EXTIO_API(int) StartHW(long freq)
{
    if(!host && !OpenHW()) return -1;
    if(running) return BLOCK;
    EnterCriticalSection(&lock);
    if(freq >= MIN_HZ && freq <= MAX_HZ) lo_hz = freq;
    LeaveCriticalSection(&lock);
    quit = 0; dirty = 1; running = 1;
    if(!wake_event) wake_event = CreateEventA(NULL, FALSE, FALSE, NULL);
    thread = CreateThread(NULL, 0, stream, NULL, 0, NULL);
    if(!thread) { running = 0; return -1; }
    SetThreadPriority(thread, THREAD_PRIORITY_ABOVE_NORMAL);
    return BLOCK;
}
EXTIO_API(void) StopHW(void)
{
    if(!thread) return;
    quit = 1; SetEvent(wake_event);
    WaitForSingleObject(thread, 5000);
    CloseHandle(thread); thread = NULL;
}
EXTIO_API(void) CloseHW(void)
{
    StopHW();
    if(host) { lr2021_host_close(host); host = NULL; }
    log_line("CloseHW");
}
EXTIO_API(int) SetHWLO(long freq)
{
    if(freq < MIN_HZ) return (int)-MIN_HZ;
    if(freq > MAX_HZ) return (int)MAX_HZ;
    EnterCriticalSection(&lock);
    bool changed = freq != lo_hz;
    lo_hz = freq;
    LeaveCriticalSection(&lock);
    if(changed) kick();
    return 0;
}
EXTIO_API(long) GetHWLO(void) { return lo_hz; }
EXTIO_API(long) GetHWSR(void) { return (long)rates[rate_idx]; }
EXTIO_API(int) GetStatus(void) { return 0; }
EXTIO_API(void) SetCallback(extio_callback cb) { callback = cb; }

/* Sample rates */
EXTIO_API(int) ExtIoGetSrates(int idx, double *rate)
{
    if(!rate || idx < 0 || idx >= (int)(sizeof(rates) / sizeof(rates[0]))) return -1;
    *rate = rates[idx];
    return 0;
}
EXTIO_API(int) ExtIoGetActualSrateIdx(void) { return rate_idx; }
EXTIO_API(int) ExtIoSetSrate(int idx)
{
    if(idx < 0 || idx >= (int)(sizeof(rates) / sizeof(rates[0]))) return -1;
    if(idx != rate_idx) {
        rate_idx = idx; kick();
        if(callback) callback(-1, extHw_Changed_SampleRate, 0.0f, NULL);
    }
    return 0;
}
EXTIO_API(long) ExtIoGetBandwidth(int idx)
{
    if(idx < 0 || idx >= (int)(sizeof(rates) / sizeof(rates[0]))) return -1;
    return (long)rates[idx];
}

/* Gain: the attenuator list and the MGC list are the same 20 levels. */
static int set_level(int idx)
{
    if(idx < 0 || idx > 19) return -1;
    EnterCriticalSection(&lock); level = idx + 1; LeaveCriticalSection(&lock);
    kick();
    return 0;
}
EXTIO_API(int) GetAttenuators(int idx, float *att)
{
    if(!att || idx < 0 || idx > 19) return 1;
    *att = (float)(idx + 1);
    return 0;
}
EXTIO_API(int) GetActualAttIdx(void) { return level - 1; }
EXTIO_API(int) SetAttenuator(int idx) { return set_level(idx); }
EXTIO_API(int) ExtIoGetMGCs(int idx, float *gain)
{
    if(!gain || idx < 0 || idx > 19) return 1;
    *gain = (float)(idx + 1);
    return 0;
}
EXTIO_API(int) ExtIoGetActualMgcIdx(void) { return level - 1; }
EXTIO_API(int) ExtIoSetMGC(int idx) { return set_level(idx); }
EXTIO_API(int) ExtIoGetAGCs(int idx, char *text)
{
    if(!text) return 1;
    if(idx == 0) { strcpy(text, "Manual"); return 0; }
    if(idx == 1) { strcpy(text, "Chip AGC"); return 0; }
    return 1;
}
EXTIO_API(int) ExtIoGetActualAGCidx(void) { return agc; }
EXTIO_API(int) ExtIoSetAGC(int idx)
{
    if(idx < 0 || idx > 1) return 1;
    agc = idx; kick();
    return 0;
}
EXTIO_API(int) ExtIoShowMGC(int idx) { return idx == 0 ? 1 : 0; }

/* Settings HDSDR saves between runs. */
EXTIO_API(int) ExtIoGetSetting(int idx, char *description, char *value)
{
    if(!description || !value) return -1;
    switch(idx) {
    case 0: strcpy(description, "SampleRateIdx"); sprintf(value, "%d", rate_idx); return 0;
    case 1: strcpy(description, "GainLevel"); sprintf(value, "%d", level); return 0;
    case 2: strcpy(description, "ChipAGC"); sprintf(value, "%d", agc); return 0;
    default: return -1;
    }
}
EXTIO_API(void) ExtIoSetSetting(int idx, const char *value)
{
    if(idx < 0 || !value) return;   /* -1, NULL: the host has no saved settings */
    int v = atoi(value);
    switch(idx) {
    case 0: if(v >= 0 && v < (int)(sizeof(rates) / sizeof(rates[0]))) rate_idx = v; break;
    case 1: if(v >= 1 && v <= 20) level = v; break;
    case 2: agc = v ? 1 : 0; break;
    }
}
