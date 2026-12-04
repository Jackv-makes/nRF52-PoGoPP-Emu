#!/bin/sh
# Build the nRF52 Pokémon GO Plus+ firmware for one of the boards and make a
# .uf2 you can drag onto it.
#
#   ./build.sh display147   Seeed XIAO 1.47" touch display (nRF52840 Plus)
#   ./build.sh meshpocket   Heltec MeshPocket, 2.13" e-ink (nRF52840)
#
# Needs arduino-cli with the Seeed nRF52 core (Seeeduino:nrf52, I use 1.1.13)
# and PlusPlusXiao/pp_device_material.h with your own device material (see
# the board's page in docs/). Anything after the board name is passed on to
# arduino-cli compile.
set -e
cd "$(dirname "$0")"

if [ ! -f PlusPlusXiao/pp_device_material.h ]; then
  echo "PlusPlusXiao/pp_device_material.h is missing, see docs/<board>.md" >&2
  exit 1
fi

BOARD="${1:-}"
[ -n "$BOARD" ] && shift || true

case "$BOARD" in
  display147)
    # Button B is on an NFC pin; CONFIG_NFCT_PINS_AS_GPIOS makes the start-up
    # code switch it to GPIO once (one UICR write, then a reset).
    FQBN=Seeeduino:nrf52:xiaonRF52840Plus
    FLAGS="-DPP_BOARD_DISPLAY147 -DCONFIG_NFCT_PINS_AS_GPIOS"
    SD6=""
    ;;
  meshpocket)
    # The MeshPocket runs the Adafruit UF2 bootloader with SoftDevice
    # S140 6.1.1, so the app links at 0x26000 (not the XIAO's 7.3.0). The
    # linker script and SoftDevice version are overridden to match.
    FQBN=Seeeduino:nrf52:xiaonRF52840Sense
    FLAGS="-DPP_BOARD_MESHPOCKET"
    SD6=1
    ;;
  *)
    echo "usage: $0 {display147|meshpocket} [extra arduino-cli args]" >&2
    exit 1
    ;;
esac

OUT="build-$BOARD"
if [ -n "$SD6" ]; then
  arduino-cli compile --fqbn "$FQBN" --build-path "$PWD/$OUT" \
    --build-property "build.ldscript=nrf52840_s140_v6.ld" \
    --build-property "build.sd_version=6.1.1" \
    --build-property "compiler.c.extra_flags=$FLAGS" \
    --build-property "compiler.cpp.extra_flags=$FLAGS" \
    "$@" PlusPlusXiao
else
  arduino-cli compile --fqbn "$FQBN" --build-path "$PWD/$OUT" \
    --build-property "compiler.c.extra_flags=$FLAGS" \
    --build-property "compiler.cpp.extra_flags=$FLAGS" \
    "$@" PlusPlusXiao
fi

DATA=$(arduino-cli config get directories.data)
UF2CONV=$(ls "$DATA"/packages/Seeeduino/hardware/nrf52/*/tools/uf2conv/uf2conv.py | tail -1)
python3 "$UF2CONV" -f 0xADA52840 -c -o "$OUT/PlusPlusXiao.uf2" "$OUT/PlusPlusXiao.ino.hex"
echo "Done: $OUT/PlusPlusXiao.uf2"
