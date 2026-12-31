@echo off
rem Runs tools/dev.sh with the bash of devkitPro, e.g. tools\dev.cmd test
setlocal
set MSYSTEM=MSYS
if not defined DEVKITPRO_WINDOWS set DEVKITPRO_WINDOWS=C:\devkitPro
"%DEVKITPRO_WINDOWS%\msys2\usr\bin\bash.exe" -l "%~dp0dev.sh" %*
