#!/bin/sh
# SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
#
# SPDX-License-Identifier: GPL-3.0-or-later
#
# C4FM transmit voice end to end (tests/unit/ysf_audio.cpp) with the
# mbevocoder sources a C62 build fetched (build_c62/mbe). Usage, from
# the repository:
#   scripts/c62/ysf_audio_test.sh <speech, s16 8 kHz raw> [work dir]
set -e
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
SRC=${MBE_SRC:-"$ROOT/build_c62/mbe/src/mbevocoder-main"}
SPEECH=$1
WORK=${2:-"$ROOT/build_ysf_audio"}
[ -d "$SRC" ] || { echo "no $SRC: build the C62 firmware first"; exit 1; }
[ -f "$SPEECH" ] || { echo "usage: $0 speech.raw [work dir]"; exit 1; }
mkdir -p "$WORK/obj"
cmake -S "$SRC" -B "$WORK/mbe" -DCMAKE_BUILD_TYPE=Release \
      -DBUILD_TESTING=OFF >/dev/null
cmake --build "$WORK/mbe" --target mbevocoder -j4 >/dev/null
INC="-I$ROOT/openrtx/include -I$SRC/include -I$WORK/mbe/include"
DEFS="-DCONFIG_YSF -DCONFIG_DMR -DCONFIG_P25_TX -DCONFIG_DSTAR \
      -DCONFIG_DPMR -DCONFIG_NXDN -Dsniprintf=snprintf"
for f in core/dv_config protocols/DMR/dmr protocols/DPMR/dpmr \
         protocols/DSTAR/dstar protocols/dv/fsk4 protocols/dv/gmsk \
         protocols/NXDN/nxdn protocols/NXDN/nxdn_l3 \
         protocols/NXDN/nxdn_modem protocols/P25/P25Coding \
         protocols/P25/P25Demod protocols/P25/P25Link protocols/P25/P25Tx \
         protocols/YSF/ysf protocols/YSF/ysf_modem rtx/dv_link; do
    gcc -c -O1 $DEFS $INC "$ROOT/openrtx/src/$f.c" \
        -o "$WORK/obj/$(basename $f).o"
done
gcc -c -O1 -DCONFIG_MBE $INC "$ROOT/openrtx/src/protocols/mbe_codec.c" \
    -o "$WORK/obj/mbe_codec.o"
g++ -O1 $DEFS $INC "$ROOT/tests/unit/ysf_audio.cpp" "$WORK"/obj/*.o \
    "$WORK/mbe/libmbevocoder.a" -lm -lpthread -o "$WORK/ysf_audio"
"$WORK/ysf_audio" "$SPEECH" "$WORK"
