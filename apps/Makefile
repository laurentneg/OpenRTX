# SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
#
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Loadable apps of the C62 (apps/README.md). Each app gives a .capp file
# in build/, installed on the radio from C62 Studio (Apps tab) or with
# scripts/c62/c62_apps.py.
#
#   make                 all apps
#   make pocsag          one app
#   make CROSS=arm-none-eabi-   another toolchain
#
# scripts/c62/build_apps.sh runs this in the openrtx-c62 container.

CROSS   ?= arm-zephyr-eabi-
CC      := $(CROSS)gcc
OBJCOPY := $(CROSS)objcopy
PYTHON  ?= python3

ROOT    := $(abspath ..)
OUT     := build

APPS    := sonde_m20 kiss_tnc pocsag

CFLAGS  := -mcpu=cortex-m33 -mthumb -mfloat-abi=hard -mfpu=fpv5-sp-d16 \
           -Os -std=gnu17 -ffreestanding -fno-common -ffunction-sections \
           -fdata-sections -fno-unwind-tables \
           -fno-asynchronous-unwind-tables -Wall -Wextra \
           -Wno-unused-parameter -Werror=implicit-function-declaration \
           -I$(ROOT)/openrtx/include -Isdk -DOAPP_BUILD
LDFLAGS := -nostdlib -nostartfiles -Wl,--gc-sections -Wl,-T,sdk/app.ld

SDK_SRC := sdk/oapp_rt.c

# Sources of each app: its folder, plus protocol code of the firmware.
sonde_m20_SRC := sonde_m20/sonde_m20.c \
                 $(ROOT)/openrtx/src/protocols/sonde/decm20.c \
                 $(ROOT)/openrtx/src/protocols/sonde/sonde_frame.c
kiss_tnc_SRC  := kiss_tnc/kiss_tnc.c \
                 $(ROOT)/openrtx/src/protocols/aprs/afsk1200.c \
                 $(ROOT)/openrtx/src/protocols/aprs/kiss.c
pocsag_SRC    := pocsag/pocsag_app.c pocsag/pocsag.c

.PHONY: all clean $(APPS)
all: $(APPS)

define APP_RULES
$(1): $(OUT)/$(1).capp

$(OUT)/$(1).elf: $$($(1)_SRC) $(SDK_SRC) sdk/app.ld sdk/oapp.h \
                 $(ROOT)/openrtx/include/apps/openrtx_app.h
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) -I$(1) $(LDFLAGS) -o $$@ $$($(1)_SRC) $(SDK_SRC) \
	    -lgcc -Wl,-Map,$(OUT)/$(1).map

$(OUT)/$(1).capp: $(OUT)/$(1).elf sdk/mkcapp.py
	$(OBJCOPY) -O binary -j .image $$< $(OUT)/$(1).bin
	$(PYTHON) sdk/mkcapp.py $(OUT)/$(1).bin $$@
endef

$(foreach a,$(APPS),$(eval $(call APP_RULES,$(a))))

clean:
	rm -f $(OUT)/*.elf $(OUT)/*.bin $(OUT)/*.capp $(OUT)/*.map

# Host test of the POCSAG decoder (any C compiler).
HOSTCC ?= cc
.PHONY: test
test:
	@mkdir -p $(OUT)
	$(HOSTCC) -O2 -Wall -Ipocsag -o $(OUT)/test_pocsag \
	    pocsag/test_pocsag.c pocsag/pocsag.c -lm
	$(OUT)/test_pocsag
