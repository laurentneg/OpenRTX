#!/bin/sh
# SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
#
# SPDX-License-Identifier: GPL-3.0-or-later
#
# P25 transmit audio end to end (tests/unit/p25_audio.cpp) with the
# mbevocoder sources a C62 build fetched (build_c62/mbe). Usage, from
# the repository: scripts/c62/p25_audio_test.sh [work directory]
set -e
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
SRC="$ROOT/build_c62/mbe/src/mbevocoder-main"
WORK=${1:-"$ROOT/build_p25_audio"}
[ -d "$SRC" ] || { echo "no $SRC: build the C62 firmware first"; exit 1; }
mkdir -p "$WORK"
cmake -S "$SRC" -B "$WORK/mbe" -DCMAKE_BUILD_TYPE=Release \
      -DBUILD_TESTING=OFF >/dev/null
cmake --build "$WORK/mbe" --target mbevocoder -j4 >/dev/null
INC="-I$ROOT/openrtx/include -I$SRC/include -I$WORK/mbe/include"
for f in P25Coding P25Demod P25Link P25Status P25Trunk P25Tx P25P2; do
    gcc -c -O1 $INC "$ROOT/openrtx/src/protocols/P25/$f.c" -o "$WORK/$f.o"
done
gcc -c -O1 $INC "$ROOT/openrtx/src/protocols/YSF/ysf_modem.c" \
    -o "$WORK/ysf_modem.o"
gcc -c -O1 -DCONFIG_MBE $INC "$ROOT/openrtx/src/protocols/mbe_codec.c" \
    -o "$WORK/mbe_codec.o"
g++ -O1 $INC "$ROOT/tests/unit/p25_audio.cpp" "$WORK"/*.o \
    "$WORK/mbe/libmbevocoder.a" -lm -lpthread -o "$WORK/p25_audio"
"$WORK/p25_audio"
