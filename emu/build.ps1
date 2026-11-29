# SOMEWHERE ELSE in a web browser, built on Windows: as emu/build.sh, with the emsdk in %USERPROFILE%\emsdk.
#   powershell -ExecutionPolicy Bypass -File emu\build.ps1
$ErrorActionPreference = 'Stop'
$env:EMSDK_QUIET = 1
. "$env:USERPROFILE\emsdk\emsdk_env.ps1" *> $null
Set-Location (Split-Path -Parent $PSScriptRoot)
$args_ = @('-O2', '-DDINGHY_HOST', '-DDINGHY_WEB', '-DAPP_VER="web"', '-Wno-unused-function',
           '-Ifirmware/hal', '-Ifirmware/src', '-Ifirmware/gen', 'firmware/src/somewhere.c',
           '-o', 'docs/play/somewhere.js',
           '-sASYNCIFY', '-sINVOKE_RUN=0', '-sMODULARIZE', '-sEXPORT_NAME=SomewhereElse', '-sENVIRONMENT=web',
           '-sEXPORTED_RUNTIME_METHODS=callMain,HEAPU8,HEAPU16,HEAP16',
           '-sSINGLE_FILE', '-sINITIAL_MEMORY=67108864', '-sSTACK_SIZE=1048576')
& emcc @args_
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
Get-ChildItem docs/play/somewhere.js | Select-Object Name, Length
