#!/bin/sh
# Reads the STM line continuity result from a running pin_test image over SWD
# (WCH-Link CMSIS-DAP + OpenOCD) without resetting the nRF. See pin_test/.
#
#   tools/pin_report.sh
set -e
HERE=$(cd "$(dirname "$0")/.." && pwd)
OPENOCD=${OPENOCD:-$HOME/.local/bin/openocd}
ELF=${ELF:-$HERE/build-pintest/zephyr/zephyr.elf}
case "${PROBE:-cmsis-dap}" in
    stlink) CFG=$HERE/boards/timetaker/tt_ble/support/openocd.cfg ;;
    *)      CFG=$HERE/boards/timetaker/tt_ble/support/openocd-cmsis-dap.cfg ;;
esac

ADDR=$(nm "$ELF" | awk '$3 == "pin_test" { print "0x" $1 }')
[ -n "$ADDR" ] || { echo "pin_test symbol not found in $ELF"; exit 1; }

# Two samples 1 s apart: the loop counter must move.
# "catch resume": an OpenOCD reset can leave the core halted in early boot.
RAW=$("$OPENOCD" -f "$CFG" -c "init" -c "catch resume" -c "sleep 200" \
	-c "mdw $ADDR 8" -c "sleep 1000" -c "mdw $ADDR 8" -c "shutdown" 2>&1 \
	| grep -E '^0x[0-9a-f]+:' | sed 's/^[^:]*: //' | tr '\n' ' ')

python3 - "$RAW" <<'EOF'
import sys
w = [int(x, 16) for x in sys.argv[1].split()]
if len(w) != 16:
    sys.exit(f"could not read the result struct ({len(w)} words)")
a, b = w[:8], w[8:]
magic, loops, stm, pull, nop, pd, pu, ok = b
if magic != 0x544E4950:
    sys.exit(f"magic 0x{magic:08X}: pin_test image not running")
print(f"CPU running: loop counter {a[1]} -> {loops} in 1 s" if loops != a[1]
      else f"CPU STUCK: loop counter stays {loops}")
names = {1: "BLE_GPIO2 P0.01 -> PA15", 4: "BLE_GPIO1 P0.04 -> PB4",
         5: "BLE_IRQ   P0.05 -> PB5", 12: "BOOT0     P0.12 -> PH2",
         14: "NRST      P0.14 -> NRST", 16: "UART1_TX  P0.16 <- PB6",
         18: "UART1_RX  P0.18 -> PB7"}
bit = lambda v, n: (v >> n) & 1
for n, name in names.items():
    level = "HIGH" if bit(nop, n) else "low "
    if pull >> n & 1:
        if bit(pd, n):
            how = "driven high (holds against nRF pull-down)"
        elif not bit(pu, n):
            how = "driven low (holds against nRF pull-up)"
        else:
            how = "follows nRF pulls: weak STM pull or NOT CONNECTED"
    else:
        how = "no-pull read only (reset/boot line)"
    print(f"  {name}: {level}  {how}")
print("PASS: all 7 STM lines high" if ok else "FAIL: not all STM lines high")
EOF
