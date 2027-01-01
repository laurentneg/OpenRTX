# SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
#
# SPDX-License-Identifier: GPL-3.0-or-later

#
# CMake configuration file for the Retevis C62 OpenRTX target
#
cmake_minimum_required(VERSION 3.20.0)

zephyr_compile_definitions(PSRAM_CHIP_SIZE=4) # 4MBytes PSRAM!

# Contacts database in storage_partition (openrtx/include/core/contacts.h)
zephyr_compile_definitions(CONFIG_CONTACTS_DB)
zephyr_compile_definitions(CONFIG_IDENTITIES)

target_sources(app
  PRIVATE
    ${OPENRTX_ROOT}/platform/mcu/CSK6011B/drivers/delays.c

    ${OPENRTX_ROOT}/platform/drivers/GPIO/gpio_zephyr.c
    ${OPENRTX_ROOT}/platform/drivers/GPIO/gpio_bk4819.c
    ${OPENRTX_ROOT}/platform/drivers/SPI/spi_zephyr.c
    ${OPENRTX_ROOT}/platform/drivers/SPI/spi_zephyr_bus.c
    ${OPENRTX_ROOT}/platform/drivers/I2C/i2c_bitbang.c

    ${OPENRTX_ROOT}/platform/drivers/baseband/BK4819.c
    ${OPENRTX_ROOT}/platform/drivers/baseband/BK1080.c

    ${OPENRTX_ROOT}/platform/drivers/NVM/c62_storage.c
    ${OPENRTX_ROOT}/platform/drivers/NVM/c62_chan_area.c
    ${OPENRTX_ROOT}/platform/drivers/NVM/channels_c62.c
    ${OPENRTX_ROOT}/platform/drivers/NVM/nvmem_c62.c
    ${OPENRTX_ROOT}/platform/drivers/NVM/contacts_c62.c
    ${OPENRTX_ROOT}/platform/drivers/NVM/identities_c62.c
    ${OPENRTX_ROOT}/platform/drivers/NVM/scan_ranges_c62.c
    ${OPENRTX_ROOT}/platform/drivers/CPS/cps_io_c62.c

    ${OPENRTX_ROOT}/platform/drivers/display/display_c62.c
    ${OPENRTX_ROOT}/platform/drivers/baseband/radio_C62.cpp
    ${OPENRTX_ROOT}/platform/drivers/keyboard/keyboard_c62.c
    ${OPENRTX_ROOT}/platform/drivers/audio/audio_c62.c
    ${OPENRTX_ROOT}/platform/drivers/audio/csk6_codec.c

    ${OPENRTX_ROOT}/platform/targets/c62/platform.c
    ${OPENRTX_ROOT}/platform/targets/c62/hwconfig.c
    ${OPENRTX_ROOT}/platform/targets/c62/dsp.c
    ${OPENRTX_ROOT}/platform/targets/c62/lsf.c
    ${OPENRTX_ROOT}/platform/targets/c62/c62_codeplug_link.c
)
target_compile_definitions(app PRIVATE CONFIG_C62_CODEPLUG_LINK)

#
# Experimental RX options, set with e.g.
#   west build -b c62 -d build_c62 . -- -DC62_BASEBAND_DUMP_BAUD=2000000
# CMake caches them in the build directory: pass them again with a new value
# or use a fresh build directory to change them.
#
# C62_WIDE_RX: widest BK4819 RX channel filter in M17 mode (REG_43 0x7e28).
# C62_BASEBAND_DUMP: stream the raw 48 kHz RX audio over the console UART,
#   muting the log. Off by default: its thread runs above the codec and
#   took the time D-STAR needed (cuts in TX, receive as if at the limit).
#   See platform/drivers/audio/baseband_dump_c62.h and
#   scripts/c62_bbdump.py.
#   M17 transmit also freezes the radio with it (cause not found yet).
# C62_REG43_SWEEP: in M17 RX, cycle REG_43 through test values, each for
#   C62_REG43_SWEEP_MS. Use it with the dump to measure each setting.
#
option(C62_WIDE_RX "Widest BK4819 RX filter in M17 mode" ON)
option(C62_BASEBAND_DUMP "Stream raw RX baseband over UART" OFF)
# C62_REMOTE: remote control over the programming cable, for automated tests
#   (scripts/c62_remote.py). The cable's TX line is the PTT pad, which
#   becomes UART RX: PTT does not work in these builds.
option(C62_REMOTE "Remote control over the programming cable (no PTT)" OFF)
# The C62 programming cables top out at 115200 baud (11.5 kB/s), far below
# the 96 kB/s of a 48 kHz s16 stream: use burst mode there. Streaming needs
# at least 1500000 baud for s16 or 921600 for 12-bit samples.
set(C62_BASEBAND_DUMP_BAUD 115200 CACHE STRING "Baseband dump baud rate")
set(C62_BASEBAND_DUMP_FORMAT 1 CACHE STRING
    "Baseband dump sample format: 1 = s16, 2 = 12-bit packed")
option(C62_BASEBAND_DUMP_BURST
       "Fill 1 MiB of PSRAM, send it, repeat (gapless at any baud rate)" OFF)
option(C62_REG43_SWEEP "Cycle REG_43 test values in M17 RX" OFF)
# C62_AM_DIAG: in AM, log four times a second the BK4819 AGC (REG_7E gain
#   index and signal strength), the RSSI and the peak and clipped samples
#   at the codec input. Changes nothing to the AM receive path.
option(C62_AM_DIAG "Log the AM AGC and codec level" OFF)
# C62_NXDN_DIAG: print every NXDN message heard in a call (layer 3, failed
#   FACCH1 CRCs, SACCH outside superframes, UDCH) on the console, from a
#   lowest-priority thread. NXDN builds only.
option(C62_NXDN_DIAG "Log the NXDN messages of a call" OFF)
# C62_TETRA: TETRA TMO downlink and DMO receive mode ("T" under key 5), decoded with
#   libtetra, which west fetches to modules/lib/libtetra.
option(C62_TETRA "TETRA receive mode" ON)
# C62_TETRA_IF_DC_FILTER: keep the BK4819 RX IF DC filter on in T mode (the
#   flat audio mode bypasses it). OFF to compare.
option(C62_TETRA_IF_DC_FILTER "BK4819 RX IF DC filter in TETRA mode" ON)
# C62_TETRA_SPEECH: play clear TETRA speech with OpenACELP, which west
#   fetches to modules/lib/openacelp.
option(C62_TETRA_SPEECH "TETRA speech with OpenACELP" ON)
set(C62_REG43_SWEEP_MS 1400 CACHE STRING "REG_43 sweep dwell time, ms")

if(C62_WIDE_RX)
  target_compile_definitions(app PRIVATE C62_WIDE_RX)
endif()
if(C62_AM_DIAG)
  target_compile_definitions(app PRIVATE C62_AM_DIAG)
endif()
if(C62_REG43_SWEEP)
  target_compile_definitions(app PRIVATE C62_REG43_SWEEP
                             C62_REG43_SWEEP_MS=${C62_REG43_SWEEP_MS})
endif()
if(C62_REMOTE AND NOT C62_BASEBAND_DUMP)
  message(FATAL_ERROR "C62_REMOTE needs C62_BASEBAND_DUMP: its replies are "
                      "dump control packets")
endif()
if(C62_REMOTE)
  target_sources(app PRIVATE ${OPENRTX_ROOT}/platform/drivers/audio/c62_remote.c)
  target_compile_definitions(app PRIVATE C62_REMOTE)
endif()
if(C62_BASEBAND_DUMP)
  target_sources(app PRIVATE
    ${OPENRTX_ROOT}/platform/drivers/audio/baseband_dump_c62.c)
  target_compile_definitions(app PRIVATE C62_BASEBAND_DUMP
    C62_BASEBAND_DUMP_BAUD=${C62_BASEBAND_DUMP_BAUD}
    C62_BASEBAND_DUMP_FORMAT=${C62_BASEBAND_DUMP_FORMAT})
  if(C62_BASEBAND_DUMP_BURST)
    target_compile_definitions(app PRIVATE C62_BASEBAND_DUMP_BURST=1)
  else()
    target_compile_definitions(app PRIVATE C62_BASEBAND_DUMP_BURST=0)
  endif()
endif()
if(C62_TETRA)
  set(C62_LIBTETRA ${WEST_TOPDIR}/modules/lib/libtetra)
  if(NOT EXISTS ${C62_LIBTETRA}/CMakeLists.txt)
    message(FATAL_ERROR "libtetra not found in ${C62_LIBTETRA}: run "
                        "'west update --group-filter +csk6', or build with "
                        "-DC62_TETRA=OFF")
  endif()
  add_subdirectory(${C62_LIBTETRA} ${CMAKE_BINARY_DIR}/libtetra)
  # Build it with the Zephyr compiler flags (CPU, FPU, ABI), without a link
  # dependency on zephyr_interface: libtetra may export its target
  target_compile_options(tetra PRIVATE
    $<TARGET_PROPERTY:zephyr_interface,INTERFACE_COMPILE_OPTIONS>)
  target_compile_definitions(tetra PRIVATE
    $<TARGET_PROPERTY:zephyr_interface,INTERFACE_COMPILE_DEFINITIONS>)
  target_include_directories(tetra PRIVATE
    $<TARGET_PROPERTY:zephyr_interface,INTERFACE_INCLUDE_DIRECTORIES>)
  target_include_directories(tetra SYSTEM PRIVATE
    $<TARGET_PROPERTY:zephyr_interface,INTERFACE_SYSTEM_INCLUDE_DIRECTORIES>)
  target_link_libraries(app PRIVATE tetra)
  target_sources(app PRIVATE
    ${OPENRTX_ROOT}/openrtx/src/protocols/TETRA/TetraBurst.c
    ${OPENRTX_ROOT}/openrtx/src/protocols/TETRA/TetraDemod.c
    ${OPENRTX_ROOT}/openrtx/src/protocols/TETRA/TetraSlots.c
    ${OPENRTX_ROOT}/openrtx/src/protocols/TETRA/TetraStatus.c
    ${OPENRTX_ROOT}/openrtx/src/rtx/OpMode_TETRA.cpp)
  target_compile_definitions(app PRIVATE CONFIG_TETRA)
  if(C62_TETRA_IF_DC_FILTER)
    target_compile_definitions(app PRIVATE C62_TETRA_IF_DC_FILTER)
  endif()

  if(C62_TETRA_SPEECH)
    set(C62_OPENACELP ${WEST_TOPDIR}/modules/lib/openacelp)
    if(NOT EXISTS ${C62_OPENACELP}/src/oa_tables_tetra.c)
      message(FATAL_ERROR "OpenACELP not found in ${C62_OPENACELP}: run "
                          "'west update --group-filter +csk6', or build with "
                          "-DC62_TETRA_SPEECH=OFF")
    endif()
    target_sources(app PRIVATE
      ${C62_OPENACELP}/src/oa_dsp.c
      ${C62_OPENACELP}/src/oa_bits.c
      ${C62_OPENACELP}/src/oa_dec.c
      ${C62_OPENACELP}/src/oa_tables_tetra.c)
    target_include_directories(app PRIVATE
      ${C62_OPENACELP}/include ${C62_OPENACELP}/src)
    target_compile_definitions(app PRIVATE CONFIG_TETRA_SPEECH)
  endif()
  target_sources(app PRIVATE
    ${OPENRTX_ROOT}/openrtx/src/protocols/TETRA/TetraSpeech.c)
endif()

#
# Conventional D-STAR, NXDN and dPMR. Off unless asked, so a normal
# c62-build stays the firmware that is already on the radio.
# -DC62_MBE=ON turns the three modes on and downloads the vocoder.
# The vocoder is not shipped and is not fetched by west update.
#
option(C62_DSTAR "D-STAR conventional mode" OFF)
option(C62_NXDN "NXDN conventional mode" OFF)
option(C62_DPMR "dPMR direct mode" OFF)
option(C62_YSF "C4FM / YSF mode" ON)
option(C62_DMR "DMR receive (Super62 DmrDemod/DmrLink stack)" OFF)
option(C62_DMR_VOICE "DMR/P25 speech (mbevocoder's decoder)" OFF)
option(C62_DMR_TX "DMR transmit (Super62 mobile/direct)" OFF)
option(C62_P25 "P25 Phase 1 receive mode" OFF)
option(C62_MBE "Download an optional AMBE vocoder into the build tree" OFF)
set(C62_DMR_TX_SRC 37271 CACHE STRING "DMR TX default radio ID if unset")
set(C62_DMR_TX_TG 37270 CACHE STRING "DMR TX default talkgroup if unset")
set(C62_MBE_URL
    "https://github.com/srcejon/mbevocoder/archive/refs/heads/main.tar.gz"
    CACHE STRING "Vocoder archive. Fetched only when C62_MBE=ON")
if(C62_MBE_URL MATCHES "szechyjs/mbevocoder")
  set(C62_MBE_URL
      "https://github.com/srcejon/mbevocoder/archive/refs/heads/main.tar.gz"
      CACHE STRING "Vocoder archive. Fetched only when C62_MBE=ON" FORCE)
endif()
set(C62_MBE_REV "" CACHE STRING "Pin appended to the vocoder extract directory")
set(C62_MBE_DIR "" CACHE PATH "Already extracted vocoder tree, skips the download")

if(C62_MBE)
  set(C62_DSTAR ON)
  set(C62_NXDN ON)
  set(C62_DPMR ON)
  set(C62_YSF ON)
  set(C62_DMR ON)
  set(C62_DMR_VOICE ON)
  # TX stays on OpenRTX dv_link (channel TG/CC/TS, mbevocoder).
  set(C62_DMR_TX OFF)
  set(C62_P25 ON)
endif()

# D-STAR / NXDN / dPMR / YSF still use dv_link + mbevocoder.
# DMR OpMode uses the Super62 demod stack; keep dmr.c in dv_link for Auto.
if(C62_DSTAR OR C62_NXDN OR C62_DPMR OR C62_YSF)
  target_sources(app PRIVATE
    ${OPENRTX_ROOT}/openrtx/src/protocols/dv/fsk4.c
    ${OPENRTX_ROOT}/openrtx/src/protocols/dv/gmsk.c
    ${OPENRTX_ROOT}/openrtx/src/protocols/DSTAR/dstar.c
    ${OPENRTX_ROOT}/openrtx/src/protocols/NXDN/nxdn.c
    ${OPENRTX_ROOT}/openrtx/src/protocols/NXDN/nxdn_l3.c
    ${OPENRTX_ROOT}/openrtx/src/protocols/NXDN/nxdn_modem.c
    ${OPENRTX_ROOT}/openrtx/src/protocols/DPMR/dpmr.c
    ${OPENRTX_ROOT}/openrtx/src/protocols/mbe_codec.c
    ${OPENRTX_ROOT}/openrtx/src/rtx/dv_link.c
    ${OPENRTX_ROOT}/openrtx/src/rtx/dv_io.c)
endif()
if(C62_DSTAR)
  target_sources(app PRIVATE
    ${OPENRTX_ROOT}/openrtx/src/rtx/OpMode_DSTAR.cpp)
  target_compile_definitions(app PRIVATE CONFIG_DSTAR)
endif()
if(C62_NXDN)
  target_sources(app PRIVATE
    ${OPENRTX_ROOT}/openrtx/src/rtx/OpMode_NXDN.cpp)
  if(C62_NXDN_DIAG)
    target_sources(app PRIVATE ${OPENRTX_ROOT}/platform/targets/c62/nxdn_diag.c)
    target_compile_definitions(app PRIVATE C62_NXDN_DIAG)
  endif()
  target_compile_definitions(app PRIVATE CONFIG_NXDN)
endif()
if(C62_DPMR)
  target_sources(app PRIVATE
    ${OPENRTX_ROOT}/openrtx/src/rtx/OpMode_DPMR.cpp)
  target_compile_definitions(app PRIVATE CONFIG_DPMR)
endif()
if(C62_YSF)
  target_sources(app PRIVATE
    ${OPENRTX_ROOT}/openrtx/src/protocols/YSF/ysf.c
    ${OPENRTX_ROOT}/openrtx/src/protocols/YSF/ysf_modem.c
    ${OPENRTX_ROOT}/openrtx/src/rtx/OpMode_YSF.cpp)
  target_compile_definitions(app PRIVATE CONFIG_YSF)
endif()
if(C62_DMR)
  # Super62 DMR physical + link layer on the flat 48 kHz discriminator.
  target_sources(app PRIVATE
    ${OPENRTX_ROOT}/openrtx/src/protocols/DMR/DmrFec.c
    ${OPENRTX_ROOT}/openrtx/src/protocols/DMR/DmrDemod.c
    ${OPENRTX_ROOT}/openrtx/src/protocols/DMR/DmrLink.c
    ${OPENRTX_ROOT}/openrtx/src/protocols/DMR/DmrStatus.c
    ${OPENRTX_ROOT}/openrtx/src/protocols/DMR/DmrVoice.c
    ${OPENRTX_ROOT}/openrtx/src/protocols/DMR/DmrSpeech.c
    ${OPENRTX_ROOT}/openrtx/src/protocols/DMR/DmrCrypt.c
    ${OPENRTX_ROOT}/openrtx/src/rtx/OpMode_DMR.cpp)
  # Legacy layer-2 kept for Auto/dv_link when those modes are built.
  if(C62_DSTAR OR C62_NXDN OR C62_DPMR OR C62_YSF)
    if(NOT C62_YSF)
      target_sources(app PRIVATE
        ${OPENRTX_ROOT}/openrtx/src/protocols/YSF/ysf_modem.c)
    endif()
    target_sources(app PRIVATE
      ${OPENRTX_ROOT}/openrtx/src/protocols/DMR/dmr.c)
    target_compile_definitions(app PRIVATE CONFIG_DMR)
  else()
    target_compile_definitions(app PRIVATE CONFIG_DMR)
  endif()
  target_compile_definitions(app PRIVATE CONFIG_DMR_RX)
  if(C62_DMR_TX)
    target_sources(app PRIVATE
      ${OPENRTX_ROOT}/openrtx/src/protocols/DMR/DmrTx.c
      ${OPENRTX_ROOT}/openrtx/src/protocols/DMR/DmrMod.c
      ${OPENRTX_ROOT}/openrtx/src/protocols/DMR/DmrTxVoice.c)
    target_compile_definitions(app PRIVATE CONFIG_DMR_TX
      C62_DMR_TX_SRC=${C62_DMR_TX_SRC} C62_DMR_TX_TG=${C62_DMR_TX_TG})
  endif()
  if(C62_P25)
    target_sources(app PRIVATE
      ${OPENRTX_ROOT}/openrtx/src/protocols/P25/P25Coding.c
      ${OPENRTX_ROOT}/openrtx/src/protocols/P25/P25Demod.c
      ${OPENRTX_ROOT}/openrtx/src/protocols/P25/P25Link.c
      ${OPENRTX_ROOT}/openrtx/src/protocols/P25/P25P2.c
      ${OPENRTX_ROOT}/openrtx/src/protocols/P25/P25Status.c
      ${OPENRTX_ROOT}/openrtx/src/protocols/P25/P25Trunk.c
      ${OPENRTX_ROOT}/openrtx/src/rtx/OpMode_P25.cpp)
    target_compile_definitions(app PRIVATE CONFIG_P25_RX)
    # Transmit: its frames, the C4FM VW IMBE encoder and the C4FM modem
    if(C62_MBE AND C62_YSF)
      target_sources(app PRIVATE
        ${OPENRTX_ROOT}/openrtx/src/protocols/P25/P25Tx.c)
      target_compile_definitions(app PRIVATE CONFIG_P25_TX)
    endif()
  endif()
  # DMR and P25 speech decode with the vocoder D-STAR, NXDN and C4FM
  # already use: mbevocoder carries mbelib-neo's API (soft-decision
  # AMBE+2 and IMBE included). lib/mbelib-neo, another version of the
  # same decoder, is built only for the Super62 transmitter
  # (C62_DMR_TX), which needs its AMBE+2 encoder.
  if(C62_DMR_VOICE AND NOT C62_MBE)
    message(FATAL_ERROR "C62_DMR_VOICE needs C62_MBE (mbevocoder)")
  endif()
  if(C62_DMR_VOICE)
    target_compile_definitions(app PRIVATE CONFIG_DMR_VOICE)
  endif()
  if(C62_DMR_VOICE AND C62_DMR_TX)
    set(MBELIB_NEO ${OPENRTX_ROOT}/lib/mbelib-neo)
    set(MBELIB_SOURCES
        ${MBELIB_NEO}/src/core/mbelib.c
        ${MBELIB_NEO}/src/core/mbe_voiced.c
        ${MBELIB_NEO}/src/core/mbe_pcm_convert.c
        ${MBELIB_NEO}/src/core/mbe_adaptive.c
        ${MBELIB_NEO}/src/core/mbe_subframe.c
        ${MBELIB_NEO}/src/core/mbe_unvoiced_fft.c
        ${MBELIB_NEO}/src/core/mbe_cpu.c
        ${MBELIB_NEO}/src/ambe/ambe3600x2450.c
        ${MBELIB_NEO}/src/ambe/ambe3600x2400.c
        ${MBELIB_NEO}/src/ambe/ambe_common.c
        ${MBELIB_NEO}/src/ecc/ecc.c
        ${MBELIB_NEO}/src/ecc/ecc_const.c
        ${MBELIB_NEO}/src/ecc/ecc_soft.c
        ${MBELIB_NEO}/src/ecc/ecc_soft_search.c
        ${MBELIB_NEO}/src/imbe/imbe7200x4400.c
        ${MBELIB_NEO}/pffft/src/pffft.c
        ${MBELIB_NEO}/pffft/src/pffft_common.c
        ${MBELIB_NEO}/openrtx_alloc.c)
    if(C62_DMR_TX)
      list(APPEND MBELIB_SOURCES
          ${MBELIB_NEO}/src/ambe/ambe3600x2450_enc.c
          ${MBELIB_NEO}/src/ambe/ambe3600x2400_enc.c
          ${MBELIB_NEO}/src/ambe/ambe_encoder.c
          ${MBELIB_NEO}/src/ambe/ambe_enc_search.c
          ${MBELIB_NEO}/src/core/mbe_encoder.c
          ${MBELIB_NEO}/src/core/mbe_speech_analysis.c
          ${MBELIB_NEO}/src/core/mbe_tone_detect.c
          ${MBELIB_NEO}/src/core/mbe_tone_fit.c)
    endif()
    set(MBELIB_DOUBLE_SOURCES
        ${MBELIB_NEO}/pffft/src/pffft.c
        ${MBELIB_NEO}/pffft/src/pffft_common.c
        ${MBELIB_NEO}/openrtx_alloc.c)
    set(MBELIB_FLOAT_SOURCES ${MBELIB_SOURCES})
    list(REMOVE_ITEM MBELIB_FLOAT_SOURCES ${MBELIB_DOUBLE_SOURCES})
    set_source_files_properties(${MBELIB_FLOAT_SOURCES} PROPERTIES
      COMPILE_OPTIONS
        "-include;${MBELIB_NEO}/openrtx_float.h;-fsingle-precision-constant")
    add_library(mbelib_neo STATIC ${MBELIB_SOURCES})
    target_compile_options(mbelib_neo PRIVATE
      $<TARGET_PROPERTY:zephyr_interface,INTERFACE_COMPILE_OPTIONS>
      -O2 -w -include ${MBELIB_NEO}/openrtx_alloc.h
      -ffp-contract=fast -fno-math-errno)
    target_compile_definitions(mbelib_neo PRIVATE
      $<TARGET_PROPERTY:zephyr_interface,INTERFACE_COMPILE_DEFINITIONS>
      MBE_OPENRTX MBE_STATIC PFFFT_STATIC_DEFINE PFFFT_SIMD_DISABLE=1)
    target_include_directories(mbelib_neo PRIVATE
      $<TARGET_PROPERTY:zephyr_interface,INTERFACE_INCLUDE_DIRECTORIES>
      ${MBELIB_NEO}/include
      ${MBELIB_NEO}/src/internal
      ${MBELIB_NEO}/pffft/include
      ${MBELIB_NEO}/pffft/include/pffft
      ${MBELIB_NEO}/pffft/src)
    target_include_directories(mbelib_neo SYSTEM PRIVATE
      $<TARGET_PROPERTY:zephyr_interface,INTERFACE_SYSTEM_INCLUDE_DIRECTORIES>)
    target_link_libraries(app PRIVATE mbelib_neo)
    target_include_directories(app PRIVATE ${MBELIB_NEO}/include)
    target_compile_definitions(app PRIVATE MBE_STATIC CONFIG_DMR_TX_VOICE)
    target_compile_definitions(mbelib_neo PRIVATE MBE_OPENRTX_ENCODER)
  endif()
endif()
# Loadable apps (Menu > Apps): Sonde M20, KISS TNC, POCSAG... are built
#   apart (apps/, scripts/c62/build_apps.sh) and installed in the 8 app
#   slots from C62 Studio; the firmware only hosts them.
option(C62_APPS "Loadable apps (Menu > Apps)" ON)
if(C62_APPS)
  target_sources(app PRIVATE
    ${OPENRTX_ROOT}/openrtx/src/core/app_host.c
    ${OPENRTX_ROOT}/openrtx/src/rtx/OpMode_APP.cpp
    ${OPENRTX_ROOT}/platform/targets/c62/app_port_c62.c)
  target_compile_definitions(app PRIVATE CONFIG_APPS)
endif()
# Auto: FM and the 8 kHz digital receivers listened to at once.
if(C62_DSTAR AND C62_NXDN AND C62_YSF AND C62_DMR)
  target_sources(app PRIVATE
    ${OPENRTX_ROOT}/openrtx/src/rtx/OpMode_AUTO.cpp)
  target_compile_definitions(app PRIVATE CONFIG_DVAUTO)
endif()

if(C62_MBE)
  set(mbe_src "")
  if(C62_MBE_DIR)
    get_filename_component(mbe_src "${C62_MBE_DIR}" ABSOLUTE
                           BASE_DIR "${OPENRTX_ROOT}")
  else()
    if(C62_MBE_URL STREQUAL "")
      message(FATAL_ERROR
        "C62_MBE is ON but no archive is set. Set C62_MBE_URL to a pinned "
        "mbevocoder archive, or C62_MBE_DIR to an extracted tree. "
        "OpenRTX does not ship the vocoder.")
    endif()
    set(mbe_tgz ${CMAKE_BINARY_DIR}/mbe/vocoder${C62_MBE_REV}.tar.gz)
    set(mbe_unpack ${CMAKE_BINARY_DIR}/mbe/src${C62_MBE_REV})
    if(NOT EXISTS ${mbe_tgz})
      file(DOWNLOAD ${C62_MBE_URL} ${mbe_tgz} STATUS mbe_st)
      list(GET mbe_st 0 mbe_code)
      if(NOT mbe_code EQUAL 0)
        file(REMOVE ${mbe_tgz})
        message(FATAL_ERROR
          "Could not download the vocoder from ${C62_MBE_URL}. "
          "Set C62_MBE_URL or C62_MBE_DIR, or build with -DC62_MBE=OFF.")
      endif()
    endif()
    file(MAKE_DIRECTORY ${mbe_unpack})
    file(ARCHIVE_EXTRACT INPUT ${mbe_tgz} DESTINATION ${mbe_unpack})
    file(GLOB mbe_roots LIST_DIRECTORIES true ${mbe_unpack}/*)
    list(LENGTH mbe_roots mbe_nroots)
    if(mbe_nroots EQUAL 0)
      message(FATAL_ERROR
        "The vocoder archive ${C62_MBE_URL} extracted nothing. "
        "Set C62_MBE_URL or C62_MBE_DIR.")
    endif()
    list(GET mbe_roots 0 mbe_src)
  endif()
  if(NOT EXISTS ${mbe_src})
    message(FATAL_ERROR
      "Vocoder directory ${mbe_src} does not exist. "
      "Set C62_MBE_URL or C62_MBE_DIR.")
  endif()
  if(NOT EXISTS ${mbe_src}/include/mbevocoder/mbevocoder.h)
    message(FATAL_ERROR
      "No mbevocoder headers at ${mbe_src}. Set C62_MBE_URL or C62_MBE_DIR.")
  endif()
  file(GLOB_RECURSE mbe_keep
    ${mbe_src}/src/*.c
    ${mbe_src}/src/*.cc
    ${mbe_src}/src/*.cpp)
  if(NOT mbe_keep)
    message(FATAL_ERROR
      "No vocoder sources under ${mbe_src}. Set C62_MBE_URL or C62_MBE_DIR.")
  endif()
  file(READ ${mbe_src}/src/decoder/mbe_compiler.h mbe_txt)
  string(REPLACE
    "#endif /* MBELIB_NEO_INTERNAL_MBE_COMPILER_H */"
    "#ifdef MBE_NO_TLS\n#undef MBE_THREAD_LOCAL\n#define MBE_THREAD_LOCAL\n#endif\n#endif /* MBELIB_NEO_INTERNAL_MBE_COMPILER_H */"
    mbe_txt "${mbe_txt}")
  file(WRITE ${mbe_src}/src/decoder/mbe_compiler.h "${mbe_txt}")
  foreach(mbe_rel
      src/analysis/imbe_vocoder/basic_op.h
      src/analysis/imbe_vocoder/basicop2.cc
      src/analysis/imbe_vocoder/rand_gen.cc)
    file(READ ${mbe_src}/${mbe_rel} mbe_txt)
    string(REPLACE "thread_local " "" mbe_txt "${mbe_txt}")
    file(WRITE ${mbe_src}/${mbe_rel} "${mbe_txt}")
  endforeach()
  file(READ ${mbe_src}/src/encoder/dstar_analysis.cpp mbe_txt)
  string(REPLACE "static thread_local double re[kFft], im[kFft];"
    "static double re[kFft] __attribute__((section(\".psram_section.mbe\")));\n    static double im[kFft] __attribute__((section(\".psram_section.mbe\")));"
    mbe_txt "${mbe_txt}")
  string(REPLACE "static const Tables t;"
    "static const Tables t __attribute__((section(\".psram_section.mbe\")));"
    mbe_txt "${mbe_txt}")
  file(WRITE ${mbe_src}/src/encoder/dstar_analysis.cpp "${mbe_txt}")
  file(READ ${mbe_src}/src/bits/ecc_api.cpp mbe_txt)
  string(REPLACE
    "static const std::array<uint32_t, 4096> t = [] {"
    "static const std::array<uint32_t, 4096> t __attribute__((section(\".psram_section.mbe\"))) = [] {"
    mbe_txt "${mbe_txt}")
  string(REPLACE
    "static const std::array<uint16_t, 2048> standard = make(ecc::HammingVariant::Standard), imbe7100 = make(ecc::HammingVariant::Imbe7100);"
    "static const std::array<uint16_t, 2048> standard __attribute__((section(\".psram_section.mbe\"))) = make(ecc::HammingVariant::Standard);\n    static const std::array<uint16_t, 2048> imbe7100 __attribute__((section(\".psram_section.mbe\"))) = make(ecc::HammingVariant::Imbe7100);"
    mbe_txt "${mbe_txt}")
  file(WRITE ${mbe_src}/src/bits/ecc_api.cpp "${mbe_txt}")
  foreach(mbe_cache
      "ambe3600x2400.c:ambe_cache"
      "ambe3600x2450.c:ambe2450_cache"
      "imbe7200x4400.c:imbe_cache")
    string(REGEX REPLACE ":.*" "" mbe_fn "${mbe_cache}")
    string(REGEX REPLACE ".*:" "" mbe_var "${mbe_cache}")
    file(READ ${mbe_src}/src/decoder/${mbe_fn} mbe_txt)
    string(REGEX REPLACE
      "static MBE_THREAD_LOCAL struct ([A-Za-z0-9_]+) ${mbe_var} = \\{0\\};"
      "static struct \\1 ${mbe_var} __attribute__((section(\".psram_section.mbe\")));"
      mbe_txt "${mbe_txt}")
    string(REPLACE "if (${mbe_var}.inited)"
      "if (${mbe_var}.inited == 0xC62A11)" mbe_txt "${mbe_txt}")
    string(REPLACE "${mbe_var}.inited = 1;"
      "${mbe_var}.inited = 0xC62A11;" mbe_txt "${mbe_txt}")
    file(WRITE ${mbe_src}/src/decoder/${mbe_fn} "${mbe_txt}")
  endforeach()
  # The AMBE encoder spends most of its time in the pitch estimator's
  # autocorrelation: 341 lags of up to 301 products per frame, each one
  # three out-of-line saturating calls. Add an exact fast path that sums
  # in 64 bits and falls back to the original loop if anything would
  # saturate (the result is bit-identical, checked on a speech corpus).
  # Patched once: the marker keeps a reconfigure from adding it twice.
  file(READ ${mbe_src}/src/analysis/imbe_vocoder/pitch_est.cc mbe_txt)
  string(FIND "${mbe_txt}" "OpenRTX C62 fast autocorr" mbe_have)
  if(mbe_have EQUAL -1)
    set(mbe_loop "\tfor(i = 0; i < PITCH_EST_FRAME - shift; i++)\n\t\tL_sum = L_add(L_sum, L_shr(L_mult(sigin[i], sigin[i + shift]), scale_shift) );")
    string(FIND "${mbe_txt}" "${mbe_loop}" mbe_at)
    if(mbe_at EQUAL -1)
      message(WARNING "C62: vocoder autocorr loop not found, encoder left as is")
    else()
      string(REPLACE "${mbe_loop}"
"\t/* OpenRTX C62 fast autocorr: no saturating calls while nothing saturates */
\tif(scale_shift >= 0 && scale_shift < 31)
\t{
\t\tlong long acc = 0;
\t\tint n = PITCH_EST_FRAME - shift, k;
\t\tfor(k = 0; k < n; k++)
\t\t{
\t\t\tWord32 p = (Word32)sigin[k] * (Word32)sigin[k + shift];
\t\t\tif(p == (Word32)0x40000000L) break;
\t\t\tacc += (Word32)(p * 2) >> scale_shift;
\t\t\tif(acc > MAX_32 || acc < MIN_32) break;
\t\t}
\t\tif(k == n) return (Word32)acc;
\t}
${mbe_loop}"
        mbe_txt "${mbe_txt}")
      file(WRITE ${mbe_src}/src/analysis/imbe_vocoder/pitch_est.cc "${mbe_txt}")
    endif()
  endif()
  # AMBE decoder: the phase-continuous voiced synthesis ran its per-sample
  # recurrence in double precision, which the Cortex-M33 does in software:
  # up to 30 ms to decode a 20 ms voiced frame, so normal speech broke up
  # in receive and whispers (unvoiced) did not. Single precision instead:
  # 81 dB SNR against the double version, 3 LSB at most, on a host test.
  file(READ ${mbe_src}/src/decoder/mbelib.c mbe_txt)
  string(FIND "${mbe_txt}" [=[        const double b = (double)pw0l + (double)deltawl;
        const double c = ((double)cw0 - (double)pw0) * (double)l / (double)(2 * N);
        const double q = pow((double)curAmp / (double)prevAmp, 1.0 / (double)N);
        double a = (double)prevAmp;
        double zr = cos((double)prev_mp->PHIl[l]), zi = sin((double)prev_mp->PHIl[l]);
        double wr = cos(b + c), wi = sin(b + c);           /* theta_1 - theta_0 */
        const double ur = cos(2.0 * c), ui = sin(2.0 * c); /* the step's own rotation */
        for (int n = 0; n < N; n++) {
            Ss[n] += (float)(2.0 * a * zr);
            const double nr = zr * wr - zi * wi, ni = zr * wi + zi * wr;
            const double vr = wr * ur - wi * ui, vi = wr * ui + wi * ur;
            zr = nr; zi = ni; wr = vr; wi = vi;
            a *= q;
        }]=] mbe_at)
  if(NOT mbe_at EQUAL -1)
    string(REPLACE [=[        const double b = (double)pw0l + (double)deltawl;
        const double c = ((double)cw0 - (double)pw0) * (double)l / (double)(2 * N);
        const double q = pow((double)curAmp / (double)prevAmp, 1.0 / (double)N);
        double a = (double)prevAmp;
        double zr = cos((double)prev_mp->PHIl[l]), zi = sin((double)prev_mp->PHIl[l]);
        double wr = cos(b + c), wi = sin(b + c);           /* theta_1 - theta_0 */
        const double ur = cos(2.0 * c), ui = sin(2.0 * c); /* the step's own rotation */
        for (int n = 0; n < N; n++) {
            Ss[n] += (float)(2.0 * a * zr);
            const double nr = zr * wr - zi * wi, ni = zr * wi + zi * wr;
            const double vr = wr * ur - wi * ui, vi = wr * ui + wi * ur;
            zr = nr; zi = ni; wr = vr; wi = vi;
            a *= q;
        }]=] [=[        /* OpenRTX C62: single precision. The Cortex-M33 FPU has no double, so this
         * loop ran in software, up to 30 ms per voiced frame. */
        const float b = pw0l + deltawl;
        const float c = (cw0 - pw0) * (float)l / (float)(2 * N);
        const float q = powf(curAmp / prevAmp, 1.0f / (float)N);
        float a = prevAmp;
        float zr = cosf(prev_mp->PHIl[l]), zi = sinf(prev_mp->PHIl[l]);
        float wr = cosf(b + c), wi = sinf(b + c);
        const float ur = cosf(2.0f * c), ui = sinf(2.0f * c);
        for (int n = 0; n < N; n++) {
            Ss[n] += 2.0f * a * zr;
            const float nr = zr * wr - zi * wi, ni = zr * wi + zi * wr;
            const float vr = wr * ur - wi * ui, vi = wr * ui + wi * ur;
            zr = nr; zi = ni; wr = vr; wi = vi;
            a *= q;
        }]=] mbe_txt "${mbe_txt}")
    file(WRITE ${mbe_src}/src/decoder/mbelib.c "${mbe_txt}")
  elseif(mbe_txt MATCHES "OpenRTX C62: single precision")
  else()
    message(WARNING "C62: vocoder voiced synthesis not found, decoder left as is")
  endif()
  # AMBE/IMBE decoder: a harmonic that starts or ends in a frame (its
  # amplitude is zero on one side: every change of pitch) did not take the
  # recurrence above but one cosf() per sample. Past 201 rad newlib's cosf()
  # goes through __kernel_rem_pio2f(), about 1500 instructions: up to 7
  # million for one 20 ms frame, longer than the frame, and the receive
  # samples that came meanwhile were lost (C4FM speech breaking up). The
  # same rotation with the linear amplitude ramp instead, and the phases
  # brought back to +-pi before any sine or cosine.
  file(READ ${mbe_src}/src/decoder/mbelib.c mbe_txt)
  if(NOT mbe_txt MATCHES "OpenRTX C62: linear ramp")
    set(mbe_loop [=[    for (int n = 0; n < N; n++) {
        float thetaln = prev_mp->PHIl[l] + ((pw0l + deltawl) * (float)n)]=])
    string(FIND "${mbe_txt}" "${mbe_loop}" mbe_at)
    if(mbe_at EQUAL -1)
      message(WARNING "C62: vocoder linear ramp not found, decoder left as is")
    else()
      string(REPLACE "${mbe_loop}" [=[    /* OpenRTX C62: linear ramp by rotation, not one cosf() per sample */
    if (MBE_EXP_AMP_INTERP != 2) {
        if (curAmp == 0.0f && prevAmp == 0.0f) {
            return;
        }
        const float b = pw0l + deltawl;
        const float c = (cw0 - pw0) * (float)l / (float)(2 * N);
        const float da = (curAmp - prevAmp) / (float)N;
        float zr = cosf(prev_mp->PHIl[l]), zi = sinf(prev_mp->PHIl[l]);
        float wr = cosf(b + c), wi = sinf(b + c);
        const float ur = cosf(2.0f * c), ui = sinf(2.0f * c);
        for (int n = 0; n < N; n++) {
            Ss[n] += 2.0f * (prevAmp + da * (float)n) * zr;
            const float nr = zr * wr - zi * wi, ni = zr * wi + zi * wr;
            const float vr = wr * ur - wi * ui, vi = wr * ui + wi * ur;
            zr = nr; zi = ni; wr = vr; wi = vi;
        }
        return;
    }

    for (int n = 0; n < N; n++) {
        float thetaln = prev_mp->PHIl[l] + ((pw0l + deltawl) * (float)n)]=]
        mbe_txt "${mbe_txt}")
      string(REPLACE
        "float zr = cosf(prev_mp->PHIl[l]), zi = sinf(prev_mp->PHIl[l]);"
        "const float phi0 = mbe_wrap_phase(prev_mp->PHIl[l]);\n        float zr = cosf(phi0), zi = sinf(phi0);"
        mbe_txt "${mbe_txt}")
      file(WRITE ${mbe_src}/src/decoder/mbelib.c "${mbe_txt}")
    endif()
  endif()
  file(READ ${mbe_src}/src/decoder/mbe_math.h mbe_txt)
  if(NOT mbe_txt MATCHES "mbe_wrap_phase")
    set(mbe_loop "static inline void\nmbe_sincosf(float x, float* s, float* c) {\n")
    string(FIND "${mbe_txt}" "${mbe_loop}" mbe_at)
    if(mbe_at EQUAL -1)
      message(FATAL_ERROR "C62: vocoder mbe_sincosf not found")
    endif()
    string(REPLACE "${mbe_loop}"
"/* OpenRTX C62: x to +-pi, 2 pi in two parts (k times the first is exact) */
static inline float
mbe_wrap_phase(float x) {
    const float k = floorf(x * 0.159154943f + 0.5f);
    return (x - k * 6.28125f) - k * 1.93530718e-3f;
}

${mbe_loop}    x = mbe_wrap_phase(x);\n"
      mbe_txt "${mbe_txt}")
    file(WRITE ${mbe_src}/src/decoder/mbe_math.h "${mbe_txt}")
  endif()
  # One translation unit for the fixed-point analysis, so the ETSI basic
  # operators (L_add, L_mult, ...) are inlined instead of called: about
  # 250 000 calls per 20 ms frame before. Same object code semantics.
  file(GLOB mbe_imbe ${mbe_src}/src/analysis/imbe_vocoder/*.cc)
  list(REMOVE_ITEM mbe_keep ${mbe_imbe})
  set(mbe_unity_txt "")
  foreach(mbe_f ${mbe_imbe})
    string(APPEND mbe_unity_txt "#include \"${mbe_f}\"\n")
  endforeach()
  file(MAKE_DIRECTORY ${CMAKE_BINARY_DIR}/mbe)
  file(WRITE ${CMAKE_BINARY_DIR}/mbe/imbe_unity.cc "${mbe_unity_txt}")
  list(APPEND mbe_keep ${CMAKE_BINARY_DIR}/mbe/imbe_unity.cc)
  set(mbe_gen ${CMAKE_BINARY_DIR}/mbe/include/mbevocoder)
  file(MAKE_DIRECTORY ${mbe_gen})
  file(WRITE ${mbe_gen}/version.h
"#ifndef MBEVOCODER_VERSION_H\n#define MBEVOCODER_VERSION_H\n#define MBEVOCODER_VERSION_MAJOR 3\n#define MBEVOCODER_VERSION_MINOR 0\n#define MBEVOCODER_VERSION_PATCH 0\n#define MBEVOCODER_VERSION \"3.0.0\"\n#endif\n")
  add_library(mbevocoder STATIC ${mbe_keep})
  target_include_directories(mbevocoder
    PUBLIC ${mbe_src}/include ${CMAKE_BINARY_DIR}/mbe/include
    PRIVATE ${mbe_src}/src ${mbe_src}/src/decoder
            ${mbe_src}/src/decoder/pffft)
  target_compile_definitions(mbevocoder
    PUBLIC MBE_STATIC
    PRIVATE MBE_BUILDING
            MBEVOCODER_CHIP_MEASURED=1
            # D-STAR: no weighted shape refinement, about 30 % of a 3600x2400
            # encode; with it the encoder thread averaged over 20 ms a frame
            # and 11-12 frames a second went out as silence.
            MBEVOCODER_DSTAR_WEIGHTED_QUANTIZER=0
            MBEVOCODER_DSTAR_PITCH_ANALYSIS=0
            MBEVOCODER_AMBE2450_PITCH_ANALYSIS=0
            MBEVOCODER_IMBE_PITCH_ANALYSIS=0
            MBEVOCODER_IMBE_VOICING_THRESHOLD=0
            MBEVOCODER_ENCODER_INPUT_GAIN=1
            MBEVOCODER_FLOAT_CLIP=0
            PFFFT_SIMD_DISABLE=1
            MBE_NO_TLS
            _USE_MATH_DEFINES)
  # A plain library gets none of Zephyr's flags, so this one was built
  # at -O0: one AMBE encode took up to 99 ms per 20 ms frame and the
  # NXDN/C4FM transmit fell behind. -O2 here only, the rest stays -Os.
  target_compile_options(mbevocoder PRIVATE
    -O2
    -mcpu=cortex-m33 -mthumb -mabi=aapcs
    -mfpu=fpv5-sp-d16 -mfloat-abi=hard -mfp16-format=ieee
    -ffunction-sections -fdata-sections -Wno-error
    -Wno-unused-parameter -Wno-sign-conversion -Wno-conversion
    -Wno-float-conversion -Wno-shadow
    $<$<COMPILE_LANGUAGE:C>:-std=gnu17>
    $<$<COMPILE_LANGUAGE:CXX>:-std=gnu++17 -fno-exceptions -fno-rtti
        -fno-threadsafe-statics>)
  set_source_files_properties(
    ${mbe_src}/src/decoder/pffft/pffft.c
    ${mbe_src}/src/decoder/pffft/fftpack.c
    PROPERTIES COMPILE_OPTIONS -w)
  target_link_libraries(mbevocoder PUBLIC m)
  target_sources(app PRIVATE
    ${OPENRTX_ROOT}/platform/targets/c62/psram_alloc.c
    ${OPENRTX_ROOT}/platform/targets/c62/cxx_alloc.cpp)
  zephyr_ld_options(
    -Wl,--wrap=malloc
    -Wl,--wrap=free
    -Wl,--wrap=calloc
    -Wl,--wrap=realloc
  )
  target_link_libraries(app PRIVATE mbevocoder)
  target_compile_definitions(app PRIVATE CONFIG_MBE)
endif()

# With the Super62 transmitter, lib/mbelib-neo and mbevocoder both export
# the mbelib API; the linker then takes the first definition of each
# function. Only that build, never the default one.
if(TARGET mbelib_neo AND TARGET mbevocoder)
  zephyr_ld_options(-Wl,--allow-multiple-definition)
endif()

# Codec2-mod (split-no-doubles), the M17 speech codec: no allocations of
# its own, the encoder or decoder state is allocated by the codec thread
set(C62_CODEC2_MOD ${WEST_TOPDIR}/modules/lib/codec2-mod)
if(NOT EXISTS ${C62_CODEC2_MOD}/src/codec2_mod.c)
  message(FATAL_ERROR "Codec2-mod not found in ${C62_CODEC2_MOD}: run "
                      "'west update --group-filter +csk6'")
endif()
file(GLOB C62_CODEC2_MOD_SRC ${C62_CODEC2_MOD}/src/*.c)
target_sources(app PRIVATE ${C62_CODEC2_MOD_SRC})
target_include_directories(app PRIVATE ${C62_CODEC2_MOD}/inc)
target_compile_definitions(app PRIVATE CONFIG_CODEC2_MOD)

message(STATUS "C62: wide RX ${C62_WIDE_RX}, TETRA ${C62_TETRA} "
               "(speech ${C62_TETRA_SPEECH}), D-STAR ${C62_DSTAR}, "
               "NXDN ${C62_NXDN}, dPMR ${C62_DPMR}, YSF ${C62_YSF}, "
               "DMR ${C62_DMR} (voice ${C62_DMR_VOICE}, tx ${C62_DMR_TX}), "
               "P25 ${C62_P25}, vocoder ${C62_MBE}, "
               "REG_43 sweep ${C62_REG43_SWEEP}, "
               "baseband dump ${C62_BASEBAND_DUMP} "
               "(${C62_BASEBAND_DUMP_BAUD} baud, format "
               "${C62_BASEBAND_DUMP_FORMAT}, burst ${C62_BASEBAND_DUMP_BURST})")

add_subdirectory(services)
zephyr_library_link_libraries(lsf_client)
zephyr_linker_sources(DATA_SECTIONS lsf_service.ld)

target_include_directories(app
  PRIVATE
    ${OPENRTX_ROOT}/platform/targets/c62
)

target_compile_definitions(app PRIVATE PLATFORM_C62)

#
# DSP firmware, flashed separately at 0x100000 (dsp_firmware partition). The
# firmware does not boot without it, and it must match the audio code, so the
# build pins one image by hash: by default it is downloaded from OpenRTX's
# lsf-zephyr-sdk, or C62_DSP_FIRMWARE (CMake or environment variable) gives a
# local copy for offline builds. Either way it ends up next to zephyr.bin.
#
set(C62_DSP_FIRMWARE_URL
    "https://raw.githubusercontent.com/OpenRTX/lsf-zephyr-sdk/2ac605527dcde3e90c814bb4175546cc7fbd36da/resources/dsp_firmware.bin")
set(C62_DSP_FIRMWARE_SHA256
    "9579b617f048c646465118f6d0b9e1b765b4d7d811ff9c8649c5754fe45a8903")
set(C62_DSP_FIRMWARE_OUT ${CMAKE_BINARY_DIR}/zephyr/dsp_firmware.bin)

if(NOT DEFINED C62_DSP_FIRMWARE AND DEFINED ENV{C62_DSP_FIRMWARE})
  set(C62_DSP_FIRMWARE $ENV{C62_DSP_FIRMWARE})
endif()

# A relative path is from the OpenRTX root. Check the hash here, as a
# mismatch in file(DOWNLOAD) stops with CMake's own error.
if(C62_DSP_FIRMWARE)
  get_filename_component(c62_dsp_local "${C62_DSP_FIRMWARE}" ABSOLUTE
                         BASE_DIR "${OPENRTX_ROOT}")
  if(EXISTS "${c62_dsp_local}")
    file(SHA256 "${c62_dsp_local}" c62_dsp_local_sha256)
  endif()
  if(NOT "${c62_dsp_local_sha256}" STREQUAL "${C62_DSP_FIRMWARE_SHA256}")
    message(FATAL_ERROR "C62_DSP_FIRMWARE ${c62_dsp_local} is missing or is "
                        "not the pinned DSP firmware (sha256 "
                        "${C62_DSP_FIRMWARE_SHA256}).")
  endif()
  configure_file("${c62_dsp_local}" "${C62_DSP_FIRMWARE_OUT}" COPYONLY)
else()
  # Skipped when the file is already there with the expected hash
  file(DOWNLOAD "${C62_DSP_FIRMWARE_URL}" "${C62_DSP_FIRMWARE_OUT}"
       EXPECTED_HASH SHA256=${C62_DSP_FIRMWARE_SHA256}
       TLS_VERIFY ON
       STATUS c62_dsp_status)
  list(GET c62_dsp_status 0 c62_dsp_error)
  if(c62_dsp_error)
    list(GET c62_dsp_status 1 c62_dsp_message)
    message(FATAL_ERROR "Could not get the C62 DSP firmware from "
                        "${C62_DSP_FIRMWARE_URL} (${c62_dsp_message}). Set "
                        "C62_DSP_FIRMWARE to a local copy with sha256 "
                        "${C62_DSP_FIRMWARE_SHA256}.")
  endif()
endif()

file(SIZE "${C62_DSP_FIRMWARE_OUT}" C62_DSP_IMAGE_BYTES)
# The app slots follow the DSP image at 0x1C0000 (c62.dts).
if(C62_DSP_IMAGE_BYTES GREATER 786432)
  message(FATAL_ERROR "C62 DSP firmware is ${C62_DSP_IMAGE_BYTES} bytes: "
                      "more than the 768 KiB before the app slots.")
endif()
target_compile_definitions(app PRIVATE
  C62_DSP_IMAGE_BYTES=${C62_DSP_IMAGE_BYTES})
message(STATUS "C62 DSP firmware: ${C62_DSP_FIRMWARE_OUT} "
               "(${C62_DSP_IMAGE_BYTES} bytes), flash at 0x100000")
