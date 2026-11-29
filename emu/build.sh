#!/bin/sh
# SOMEWHERE ELSE in a web browser: the firmware compiled to WebAssembly (Emscripten), for the play page docs/play.html.
#   sh emu/build.sh            (needs emcc on the PATH: https://emscripten.org/docs/getting_started/)
# Out: docs/play/somewhere.js (the wasm inside it, so the page also runs from the disk). The page: docs/play.html, docs/play/emu.js.
set -e
cd "$(dirname "$0")/.."
emcc -O2 -DDINGHY_HOST -DDINGHY_WEB -DAPP_VER='"web"' -Wno-unused-function \
    -Ifirmware/hal -Ifirmware/src -Ifirmware/gen firmware/src/somewhere.c \
    -o docs/play/somewhere.js \
    -sASYNCIFY -sINVOKE_RUN=0 -sMODULARIZE -sEXPORT_NAME=SomewhereElse -sENVIRONMENT=web \
    -sEXPORTED_RUNTIME_METHODS=callMain,HEAPU8,HEAPU16,HEAP16 \
    -sSINGLE_FILE -sINITIAL_MEMORY=67108864 -sSTACK_SIZE=1048576
ls -l docs/play/somewhere.js
