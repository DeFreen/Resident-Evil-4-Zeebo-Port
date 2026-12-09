@echo off
setlocal EnableExtensions DisableDelayedExpansion
if not defined ELF2MOD_REAL goto :missing_converter
if "%~3"=="" goto :bad_arguments
set "INPUT_ELF=%~3"
set "OUTPUT_MOD=%~2"
set "INPUT_ELF=%INPUT_ELF:/=\%"
set "OUTPUT_MOD=%OUTPUT_MOD:/=\%"
for %%I in ("%INPUT_ELF%") do set "INPUT_ELF=%%~fI"
for %%I in ("%OUTPUT_MOD%") do set "OUTPUT_MOD=%%~fI"
set "PREP_ELF=%INPUT_ELF%.elf2mod.elf"
set "PREP_LOG=%INPUT_ELF%.elf2mod.log"
set "PREP_SCRIPT=%~dp0strip_v4bx_relocs.ps1"
set "POWERSHELL_EXE=%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe"
if not exist "%INPUT_ELF%" goto :missing_input
if not exist "%ELF2MOD_REAL%" goto :missing_converter
if not exist "%PREP_SCRIPT%" goto :missing_script
if not exist "%POWERSHELL_EXE%" goto :missing_powershell
copy /Y "%INPUT_ELF%" "%PREP_ELF%" >nul
if errorlevel 1 goto :copy_failed
"%POWERSHELL_EXE%" -NoProfile -ExecutionPolicy Bypass -File "%PREP_SCRIPT%" "%PREP_ELF%" > "%PREP_LOG%" 2>&1
set "PREP_RESULT=%ERRORLEVEL%"
type "%PREP_LOG%"
if not "%PREP_RESULT%"=="0" exit /b 1
"%SystemRoot%\System32\findstr.exe" /C:"ELF2MOD prep:" "%PREP_LOG%" >nul
if errorlevel 1 exit /b 1
"%ELF2MOD_REAL%" -o "%OUTPUT_MOD%" "%PREP_ELF%"
exit /b %errorlevel%

:bad_arguments
echo ERROR: elf2mod wrapper expects -o output.mod input.elf.
exit /b 2
:missing_input
echo ERROR: Input ELF not found: "%INPUT_ELF%"
exit /b 2
:missing_converter
echo ERROR: elf2mod executable not found: "%ELF2MOD_REAL%"
exit /b 2
:missing_script
echo ERROR: ELF preparation script not found: "%PREP_SCRIPT%"
exit /b 2
:missing_powershell
echo ERROR: PowerShell executable not found: "%POWERSHELL_EXE%"
exit /b 2
:copy_failed
echo ERROR: Cannot copy "%INPUT_ELF%" to "%PREP_ELF%".
exit /b 1
