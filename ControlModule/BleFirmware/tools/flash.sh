#!/bin/sh
# Flashes the BLE bridge with xPack OpenOCD: WCH-Link (CMSIS-DAP) by default.
# BENCH_TESTS.md T1.
#
#   tools/flash.sh                 program build/zephyr/zephyr.hex, verify, run
#   tools/flash.sh --recover       mass erase + unlock first (APPROTECT, a new
#                                  module with a Raytac test image)
#   HEX=build-debug/zephyr/zephyr.hex tools/flash.sh
#   PROBE=stlink tools/flash.sh    ST-LINK instead of the WCH-Link (CMSIS-DAP)
#
# Default probe: the WCH-Link in CMSIS-DAP mode. The ST-LINK V3 cannot open
# the nRF's access ports (support/openocd-cmsis-dap.cfg).
#
# After programming it makes sure UICR.APPROTECT reads 0x5A (HwDisabled),
# on silicon with the new APPROTECT only (build code B0 and later).
# Newer nRF52 revisions lock the debug port at every reset unless that word
# says otherwise; the firmware (NCS default, NRF_APPROTECT_USE_UICR) copies it
# into APPROTECT.DISABLE at boot. OpenOCD's nrf52_recover leaves UICR erased
# (0xFFFFFFFF = protected), so without this step the next reset would lock
# SWD again. Release images keep it open too (guide §13 open question 3).
# Build code A0 parts (FICR INFO.VARIANT "AAA0", the first bench modules) have
# the old APPROTECT: erased UICR (0xFF) already means open, 0x5A is not a
# defined value there, so the script leaves UICR alone.
set -e
HERE=$(cd "$(dirname "$0")/.." && pwd)
OPENOCD=${OPENOCD:-$HOME/.local/bin/openocd}
HEX=${HEX:-$HERE/build/zephyr/zephyr.hex}
case "${PROBE:-cmsis-dap}" in
    stlink) CFG=$HERE/boards/timetaker/tt_ble/support/openocd.cfg ;;
    *)      CFG=$HERE/boards/timetaker/tt_ble/support/openocd-cmsis-dap.cfg ;;
esac

RECOVER=""
if [ "$1" = "--recover" ]; then
    RECOVER="nrf52_recover;"
fi
[ -f "$HEX" ] || { echo "no image: $HEX (run tools/build.sh)"; exit 1; }

exec "$OPENOCD" -f "$CFG" -c "
init
$RECOVER
reset halt
program {$HEX} verify
set approtect [mrw 0x10001208]
set build [expr {([mrw 0x10000104] >> 8) & 0xFF}]
if {\$build == 0x41} {
    echo {build code Ax: old APPROTECT, UICR left erased (debug port open)}
} elseif {\$approtect == 0xFFFFFFFF} {
    flash fillw 0x10001208 0x0000005A 1
    echo {UICR.APPROTECT written: 0x5A (debug port stays open)}
} elseif {\$approtect != 0x5A} {
    echo [format {UICR.APPROTECT = 0x%08X: not erased, cannot open it without --recover} \$approtect]
}
reset run
shutdown
"
