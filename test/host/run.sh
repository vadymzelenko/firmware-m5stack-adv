#!/usr/bin/env bash
# Builds the pocket apps for the PC and runs their tests. SHOTS=dir also saves screenshots (PPM).
set -euo pipefail
cd "$(dirname "$0")/../.."
OUT=${OUT:-/tmp/pocket-host}
rm -rf "$OUT"
mkdir -p "$OUT/sd1" "$OUT/sd2"
FLAGS="-std=gnu++17 -O1 -g -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=undefined -DPOCKET_HOST -Isrc -Itest/host -Ilib/TFT_eSPI"
SRC="src/modules/pocket/gfx.cpp src/modules/pocket/ui.cpp src/modules/pocket/fsops.cpp src/modules/pocket/playlist.cpp \
     src/modules/pocket/text_apps.cpp src/modules/pocket/files.cpp src/modules/pocket/player.cpp src/modules/pocket/phone_screen.cpp test/host/host.cpp \
     test/host/test_logic.cpp test/host/test_ui.cpp"
pids=()
${CC:-gcc} -O1 -c src/modules/pocket/qrcodegen/qrcodegen.c -o "$OUT/qrcodegen.o"
for f in $SRC; do
    ${CXX:-g++} $FLAGS -c "$f" -o "$OUT/$(basename "$f" .cpp).o" & pids+=($!)
done
for p in "${pids[@]}"; do wait "$p"; done
COMMON="$OUT/gfx.o $OUT/ui.o $OUT/fsops.o $OUT/playlist.o $OUT/text_apps.o $OUT/files.o $OUT/player.o $OUT/phone_screen.o $OUT/qrcodegen.o $OUT/host.o"
${CXX:-g++} $FLAGS $COMMON "$OUT/test_logic.o" -o "$OUT/test_logic"
${CXX:-g++} $FLAGS $COMMON "$OUT/test_ui.o" -o "$OUT/test_ui"
"$OUT/test_logic" "$OUT/sd1" & a=$!
"$OUT/test_ui" "$OUT/sd2" & b=$!
wait $a
wait $b
