@echo off
setlocal EnableExtensions EnableDelayedExpansion
set "PLATFORM=%BREWMP_PLATFORM%"
if not defined PLATFORM set "PLATFORM=C:\Program Files (x86)\Qualcomm\Brew MP SDK\Platforms\BREW 4.0.2 SP19\sdk"
for %%I in ("%PLATFORM%") do set "PLATFORM=%%~sI"
set "MAKE_EXE=%MAKE%"
if not defined MAKE_EXE set "MAKE_EXE=C:\GnuWin32\bin\make.exe"
set "ARMCC_EXE=%ARMCC%"
if not defined ARMCC_EXE set "ARMCC_EXE=C:\PROGRA~2\GNUTOO~1\4195F~1.920\bin\arm-none-eabi-gcc.exe"
if not exist "%MAKE_EXE%" goto :missing
if not exist "%ARMCC_EXE%" goto :missing
if not exist "%PLATFORM%\..\make.d\defines.min" goto :missing
for %%I in ("%PLATFORM%\..\..\..\TOOLSE~1.154\bin\elf2mod.exe") do set "ELF2MOD_REAL=%%~sI"
if not exist "%ELF2MOD_REAL%" goto :missing
for %%I in ("%ARMCC_EXE%") do set "ARM_BIN=%%~dpI"
set "PATH=%ARM_BIN%;%PATH%"
set "BREWMP_PLATFORM=%PLATFORM%"
set "TARGETS=clean install"
if /I "%~1"=="incremental" set "TARGETS=install"
pushd "%~dp0"
if not exist "generated\engine-vm\engine.mk" (
    echo ERROR: prepared engine sources are missing from generated\engine-vm.
    popd
    exit /b 4
)
echo [RE4 Zeebo - recovered engine and GLES10]
"%MAKE_EXE%" -f generated/engine-vm/engine.mk
if errorlevel 1 (
    set "ERR=!ERRORLEVEL!"
    popd
    exit /b !ERR!
)
"%MAKE_EXE%" SHELL=cmd -f re4_zeebo.mak V=armgcc_Debug ARMCC=%ARMCC_EXE% ELF2MOD=elf2mod_wrapper.cmd %TARGETS% MIF_INSTALL_DIR=DEVICE MOD_INSTALL_DIR=DEVICE
if errorlevel 1 (
    set "ERR=!ERRORLEVEL!"
    popd
    exit /b !ERR!
)
if not exist "DEVICE\re4_zeebo\re4_zeebo.mod" (
    echo ERROR: module was not generated.
    popd
    exit /b 3
)
if not exist "DEVICE\re4_zeebo\data" mkdir "DEVICE\re4_zeebo\data"
if not exist "DEVICE\re4_zeebo\save" mkdir "DEVICE\re4_zeebo\save"
echo Install DEVICE content under fs:/mod. Data: fs:/mod/re4_zeebo/data/game.zpk
echo Log: fs:/card0/log/re4_zeebo.log
popd
exit /b 0
:missing
echo ERROR: BREW SDK, ARM GCC, make or elf2mod was not found inside the VM.
echo SDK: %PLATFORM%
echo GCC: %ARMCC_EXE%
echo Make: %MAKE_EXE%
echo elf2mod: %ELF2MOD_REAL%
exit /b 2
