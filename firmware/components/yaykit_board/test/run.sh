#!/usr/bin/env bash
# Host tests for the pure C parts of yaykit_board (no ESP-IDF needed).
set -euo pipefail
cd "$(dirname "$0")"
OUT=$(mktemp -d)
trap 'rm -rf "$OUT"' EXIT
cc -std=c11 -Wall -Wextra -Werror -O1 -I../include -o "$OUT/test_board" test_board.c ../yk_board_logic.c ../rtc_regs.c ../yk_font_pack.c ../board_speaker.c
"$OUT/test_board"
# The battery ADC's calibration in RTC memory is the Yay main firmware's alone (Kconfig YK_BOARD_CAL_RTC): off by default,
# turned on in yay/sdkconfig.defaults and nowhere else, and s_cal_rtc touched only behind it, so an app's image (another
# RTC_NOINIT layout) never has it. scripts/build-system.sh checks the built images too (Yay has it, the recovery not).
python3 -I - .. ../../.. <<'PY'
import glob, os, re, sys
board, firmware = sys.argv[1:3]
kconfig = open(os.path.join(board, "Kconfig"), encoding="utf-8").read()
m = re.search(r"config YK_BOARD_CAL_RTC\n(.*?)(?=\nconfig |\nendmenu)", kconfig, re.S)
if not m or "default n" not in m.group(1):
    sys.exit("yaykit_board/Kconfig: YK_BOARD_CAL_RTC must default to n")
# The committed settings (sdkconfig.<anything>, the shared defaults), not a build's own sdkconfig.
files = [p for p in glob.glob(os.path.join(firmware, "*", "sdkconfig.*")) if not p.endswith(".old")]
files += glob.glob(os.path.join(firmware, "..", "config", "*.defaults"))
on = [p for p in files if re.search(r"^CONFIG_YK_BOARD_CAL_RTC=y", open(p, encoding="utf-8").read(), re.M)]
if [os.path.relpath(p, firmware) for p in on] != ["yay/sdkconfig.defaults"]:
    sys.exit("CONFIG_YK_BOARD_CAL_RTC=y must be in yay/sdkconfig.defaults alone, not %s" % [os.path.relpath(p, firmware) for p in on])
src = open(os.path.join(board, "board_power.c"), encoding="utf-8").read()
depth, inside = 0, []
for line in src.splitlines():
    if re.match(r"\s*#if CONFIG_YK_BOARD_CAL_RTC\b", line): inside.append(True); continue
    if re.match(r"\s*#if", line): inside.append(False); continue
    if re.match(r"\s*#endif", line) and inside: inside.pop(); continue
    if "s_cal_rtc" in line and not any(inside):
        sys.exit("board_power.c: s_cal_rtc outside #if CONFIG_YK_BOARD_CAL_RTC: " + line.strip())
print("yaykit_board: the calibration's RTC copy is Yay's alone (Kconfig default n, yay/sdkconfig.defaults, guarded)")
PY
rm -rf "$OUT"
