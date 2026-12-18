@echo off
rem ExtIO_LR2021.dll for HDSDR (32-bit): Visual Studio 2019 or later with C++, x86, static CRT.
setlocal
set VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set VS=%%i
if not defined VS (echo Visual Studio with C++ not found & exit /b 1)
call "%VS%\VC\Auxiliary\Build\vcvars32.bat" >nul
cd /d %~dp0
if not exist obj mkdir obj
cl /nologo /O2 /MT /std:c11 /experimental:c11atomics /W3 /D_CRT_SECURE_NO_WARNINGS /I..\include /I..\src\host extio_lr2021.c ..\src\host\host.c ..\src\host\host_server.c ..\src\host\host_spidev.c ..\src\host\host_win32.c ..\src\lr2021_bridge.c ..\src\lr2021_bridge_server.c ..\src\lr2021_sim.c ..\src\lr2021_iq.c ..\src\lr2021_iq_queue.c ..\src\lr2021_iq_dev.c ..\src\lr2021_iq_tx.c /Fo.\obj\ /LD /Fe:ExtIO_LR2021.dll /link /DEF:ExtIO_LR2021.def ws2_32.lib setupapi.lib advapi32.lib user32.lib || exit /b 1
if "%1"=="test" cl /nologo /O2 /W3 /D_CRT_SECURE_NO_WARNINGS test_extio.c /Fo.\obj\ /Fe:test_extio.exe || exit /b 1
