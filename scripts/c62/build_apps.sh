#!/bin/bash
# SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
#
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Builds the loadable apps of the C62 (apps/README.md): one .capp file per
# app in apps/build, to install from C62 Studio (Apps tab) or with
# scripts/c62/c62_apps.py. Arguments go to make: an app name, "test"...
#
# With arm-zephyr-eabi-gcc on the PATH make runs here; otherwise in the
# openrtx-c62 image (scripts/c62/Dockerfile). DOCKER="sudo docker" if
# docker needs it.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/../.." && pwd)

if command -v arm-zephyr-eabi-gcc >/dev/null; then
    exec make -C "$ROOT/apps" "$@"
fi

${DOCKER:-docker} run --rm --user "$(id -u):$(id -g)" -v "$ROOT":/src \
    -w /src/apps --entrypoint bash openrtx-c62 -c \
    'export PATH=$(ls -d /opt/zephyr-sdk-*/arm-zephyr-eabi/bin | head -1):$PATH
     make "$@"' make "$@"
