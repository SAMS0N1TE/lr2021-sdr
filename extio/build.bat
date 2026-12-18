@echo off
rem ExtIO_LR2021.dll for HDSDR (32-bit): MSVC x86, static CRT.
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars32.bat" >nul
cd /d %~dp0
if not exist obj mkdir obj
cl /nologo /O2 /MT /std:c11 /experimental:c11atomics /W3 /D_CRT_SECURE_NO_WARNINGS /I..\include /I..\src\host extio_lr2021.c ..\src\host\host.c ..\src\host\host_server.c ..\src\host\host_spidev.c ..\src\host\host_win32.c ..\src\lr2021_bridge.c ..\src\lr2021_bridge_server.c ..\src\lr2021_sim.c ..\src\lr2021_iq.c ..\src\lr2021_iq_queue.c ..\src\lr2021_iq_dev.c ..\src\lr2021_iq_tx.c /Fo.\obj\ /LD /Fe:ExtIO_LR2021.dll /link /DEF:ExtIO_LR2021.def ws2_32.lib setupapi.lib advapi32.lib user32.lib
