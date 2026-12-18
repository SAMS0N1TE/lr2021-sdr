/* Loads ExtIO_LR2021.dll as HDSDR does and checks the stream. */
#include <windows.h>
#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>
#include <math.h>
typedef void (*cb_t)(int, int, float, void *);
static volatile long pairs, blocks, events;
static double pw_sum, pw_max; static long pw_n;
static void __cdecl cb(int cnt, int status, float off, void *iq)
{
    if(cnt < 0) { events++; printf("callback status %d\n", status); return; }
    const int16_t *s = iq; double p = 0;
    for(int i = 0; i < cnt * 2; i++) p += (double)s[i] * s[i];
    p /= cnt; pw_sum += p; pw_n++; if(p > pw_max) pw_max = p;
    pairs += cnt; blocks++;
}
#define F(name, ret, args) typedef ret (__stdcall *name##_t) args; name##_t name = (name##_t)GetProcAddress(d, #name); if(!name) { printf("missing %s\n", #name); return 1; }
int main(int argc, char **argv)
{
    HMODULE d = LoadLibraryA(argc > 1 ? argv[1] : "ExtIO_LR2021.dll");
    if(!d) { printf("LoadLibrary failed %lu\n", GetLastError()); return 1; }
    F(InitHW, bool, (char *, char *, int *)); F(OpenHW, bool, (void)); F(StartHW, int, (long));
    F(StopHW, void, (void)); F(CloseHW, void, (void)); F(SetCallback, void, (cb_t)); F(SetHWLO, int, (long));
    F(GetHWSR, long, (void)); F(ExtIoSetSrate, int, (int)); F(ExtIoSetMGC, int, (int)); F(ExtIoSetAGC, int, (int));
    /* HDSDR's order: settings restore (-1, NULL when it has none) before InitHW. */
    typedef void (__stdcall *setset_t)(int, const char *);
    typedef int (__stdcall *getset_t)(int, char *, char *);
    setset_t ExtIoSetSetting = (setset_t)GetProcAddress(d, "ExtIoSetSetting");
    getset_t ExtIoGetSetting = (getset_t)GetProcAddress(d, "ExtIoGetSetting");
    ExtIoSetSetting(-1, NULL); ExtIoSetSetting(0, NULL); ExtIoSetSetting(1, "13");
    printf("ExtIoGetSetting(NULL) -> %d\n", ExtIoGetSetting(0, NULL, NULL));
    char name[16], model[16]; int type = 0;
    bool ok = InitHW(name, model, &type);
    printf("InitHW %d name=%s model=%s type=%d\n", ok, name, model, type);
    printf("OpenHW %d\n", OpenHW());
    SetCallback(cb);
    { int b = StartHW(433198000); printf("StartHW %d rate %ld\n", b, GetHWSR()); }
    for(int phase = 0; phase < 4; phase++) {
        if(phase == 1) { printf("SetHWLO 915 MHz -> %d\n", SetHWLO(915000000)); }
        if(phase == 2) { { int r = ExtIoSetSrate(0); printf("ExtIoSetSrate(0) -> %d, rate %ld\n", r, GetHWSR()); } }
        if(phase == 3) { printf("MGC level 18 -> %d, then AGC\n", ExtIoSetMGC(17)); Sleep(2000); ExtIoSetAGC(1); }
        pairs = blocks = 0; pw_sum = pw_max = 0; pw_n = 0;
        DWORD t0 = GetTickCount(); Sleep(8000); double el = (GetTickCount() - t0) / 1000.0;
        printf("phase %d: %.0f pairs/s, %ld blocks, mean power %.1f dB, max block %.1f dB\n", phase,
               pairs / el, blocks, 10 * log10(pw_sum / (pw_n ? pw_n : 1) + 1e-9), 10 * log10(pw_max + 1e-9));
    }
    StopHW(); CloseHW();
    printf("closed\n");
    return 0;
}
