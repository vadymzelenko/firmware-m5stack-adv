#!/usr/bin/env bash
# Builds the pocket apps for the PC and runs their tests. SHOTS=dir also saves screenshots (PPM).
set -euo pipefail
cd "$(dirname "$0")/../.."
OUT=${OUT:-/tmp/pocket-host}
rm -rf "$OUT"
mkdir -p "$OUT/sd1" "$OUT/sd2"
FLAGS="-std=gnu++17 -O1 -g -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=undefined -DPOCKET_HOST -Isrc -Itest/host -Ilib/TFT_eSPI"
JS=${JS:-.pio/libdeps/m5stack-cardputer/mquickjs}
JSOBJ=""
if [ -f "$JS/mquickjs.c" ]; then # the real parser for the code editor
    mkdir -p "$OUT/js"
    JF="-O1 -w -I$OUT/js -I$JS -D_GNU_SOURCE"
    ${CC:-gcc} $JF "$JS/mqjs_stdlib.c" "$JS/mquickjs_build.c" "$JS/cutils.c" -o "$OUT/js/gen"
    "$OUT/js/gen" -a >"$OUT/js/mquickjs_atom.h"
    "$OUT/js/gen" >"$OUT/js/mqjs_stdlib.h"
    for f in mquickjs cutils dtoa libm; do ${CC:-gcc} $JF -c "$JS/$f.c" -o "$OUT/js/$f.o" & done
    ${CC:-gcc} $JF -c test/host/js_stdlib.c -o "$OUT/js/js_stdlib.o"
    wait
    JSOBJ="$OUT/js/mquickjs.o $OUT/js/cutils.o $OUT/js/dtoa.o $OUT/js/libm.o $OUT/js/js_stdlib.o -lm"
    FLAGS="$FLAGS -DHAVE_JS -isystem $JS"
else
    echo "note: the JavaScript engine is not installed, build the firmware once to test its parser too"
fi
python3 test/host/gen_js_api.py
SRC="src/modules/pocket/gfx.cpp src/modules/pocket/icons.cpp src/modules/pocket/shell.cpp src/modules/pocket/music.cpp src/modules/pocket/logic/js_lang.cpp src/modules/pocket/ui.cpp src/modules/pocket/fsops.cpp src/modules/pocket/playlist.cpp \
     src/modules/pocket/text_apps.cpp src/modules/pocket/files.cpp src/modules/pocket/player.cpp src/modules/pocket/phone_screen.cpp test/host/host.cpp \
     test/host/test_logic.cpp test/host/test_ui.cpp"
pids=()
${CC:-gcc} -O1 -c src/modules/pocket/qrcodegen/qrcodegen.c -o "$OUT/qrcodegen.o"
for f in $SRC; do
    ${CXX:-g++} $FLAGS -c "$f" -o "$OUT/$(basename "$f" .cpp).o" & pids+=($!)
done
for p in "${pids[@]}"; do wait "$p"; done
COMMON="$OUT/icons.o $OUT/shell.o $OUT/music.o $OUT/js_lang.o $OUT/gfx.o $OUT/ui.o $OUT/fsops.o $OUT/playlist.o $OUT/text_apps.o $OUT/files.o $OUT/player.o $OUT/phone_screen.o $OUT/qrcodegen.o $OUT/host.o $JSOBJ"
${CXX:-g++} $FLAGS "$OUT/test_logic.o" $COMMON -o "$OUT/test_logic"
${CXX:-g++} $FLAGS "$OUT/test_ui.o" $COMMON -o "$OUT/test_ui"
"$OUT/test_logic" "$OUT/sd1" & a=$!
"$OUT/test_ui" "$OUT/sd2" & b=$!
wait $a
wait $b
