#!/usr/bin/env bash
# Host tests for the pure parts of yaykit_ui (no ESP-IDF, LVGL stubbed): the rim, subtitles, notices, Yay; the app
# ring, the app catalog, the hint arrow and 「我的应用」; the system pull-down's words (test_sheet.c); the Tikpal mark's checks (test_ui.c) and its arrival against
# the brand kit's own state-spec.json (test_mark.c; python3 reads the file).
set -euo pipefail
cd "$(dirname "$0")"
OUT=$(mktemp -d)
trap 'rm -rf "$OUT"' EXIT
# The four languages' words (yaykit_strings, Yay 0.1.19 4.7).
WORDS=../../yaykit_strings
WORDS_I="-I$WORDS/include -I$WORDS/generated -I$WORDS/test"
WORDS_C="$WORDS/yk_words.c $WORDS/generated/yk_strings.c"
# The account's accent (yk_accent.c, 0.1.19 4.7): what yk_ui_logic's rim colours read; the original without a device.
ACCENT_I="-I../generated"
ACCENT_C="../yk_accent.c"
cc $ACCENT_I $WORDS_I -std=c11 -Wall -Wextra -Werror -O1 -I.. -I../include -Istub -o "$OUT/test_ui" test_ui.c ../yk_ui_logic.c $WORDS_C $ACCENT_C -lm
"$OUT/test_ui"
# The shared notices' words in the four languages, held to yay/test/text_width.h (两套部署 · 语音单独同意 V3), and the
# notice line's height worked out from the widest (YK_NOTICE_Y, 2026-11-22). A kit has no yay/, and goes without it (as
# yaykit_app's).
if [ -f ../../../yay/test/text_width.h ]; then
  cc $ACCENT_I $WORDS_I -std=gnu11 -Wall -Wextra -Werror -O1 -I.. -I../include -Istub -I../../../yay/test \
    -o "$OUT/test_words_fit" test_words_fit.c ../yk_ui_logic.c ../yk_more_logic.c ../yk_apps_logic.c $WORDS_C $ACCENT_C -lm
  "$OUT/test_words_fit"
else
  echo "yk_notice words: widths left out (no yay/test/text_width.h)"
fi
# The catalog's reads from flash into PSRAM (yk_catalog.c, B-038 固件总策划 12-02): the flash driver goes through an
# internal buffer as big as each read (up to 16 KB), so icons (ARGB8888 is 16 KB) and the comparison with what is on
# flash are read 4 KB at a time; only the 64-byte header and the table (8 entries of 128 bytes) are read whole.
python3 -I - ../yk_catalog.c <<'PY'
import re, sys
c = open(sys.argv[1], encoding="utf-8").read()
assert "#define PIECE 4096" in c, "PIECE"
reads = re.findall(r"esp_partition_read\(p, ([^,]+), ([^,]+), (.+?)\)(?:;| ==| !=)", c)
whole = sorted((at.strip(), n.strip()) for at, _, n in reads)
assert whole == sorted([("at + done", "size - done < PIECE ? size - done : PIECE"), ("at + done", "n"), ("0", "sizeof(h)"),
                        ("YK_CATALOG_TABLE_AT", "len"), ("0", "YK_CATALOG_HEADER")]), whole
assert "read_pieces(p, e->icon_offset, buf, bytes)" in c, "the icon whole"
assert "const size_t n = size - done < PIECE ? size - done : PIECE;" in c, "the comparison's pieces"
assert "on_flash(p, YK_CATALOG_TABLE_AT, img + YK_CATALOG_TABLE_AT, used - YK_CATALOG_TABLE_AT, old)" in c, "the comparison whole"
PY
# Every app here puts the line at YK_NOTICE_Y (2026-11-22: all of them moved together), and 0 means it too.
python3 -I - ../yk_notice.c ../../.. <<'PY'
import glob, os, re, sys
assert "const int cy = y ? y : YK_NOTICE_Y;" in open(sys.argv[1]).read(), "0 is YK_NOTICE_Y"
calls = []
for path in sorted(glob.glob(os.path.join(sys.argv[2], "*", "main", "*.c"))):
    for arg in re.findall(r"yk_notice_create\([^,]+,\s*([^)]+)\)", open(path).read()):
        calls.append((os.path.relpath(path, sys.argv[2]), arg.strip()))
wrong = [c for c in calls if c[1] != "YK_NOTICE_Y"]
assert not wrong, f"the notice line elsewhere than YK_NOTICE_Y: {wrong}"
print(f"yk_notice line: at YK_NOTICE_Y in {len(calls)} app(s)")
PY
cc $ACCENT_I $WORDS_I -std=gnu11 -Wall -Wextra -Werror -O1 -I.. -I../include -Istub -o "$OUT/test_apps" test_apps.c ../yk_apps_logic.c \
  ../yk_ui_logic.c $WORDS_C $ACCENT_C -lm
"$OUT/test_apps"
# yk_apps.c itself, drawn on a screen that keeps who drew each pixel last (stub_apps/, 审 #4122): the ring's middle has the
# buddy or words, never one over the other, and what is taken away leaves nothing of itself.
cc $ACCENT_I $WORDS_I -std=gnu11 -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined -Istub_apps -I.. -I../include -Istub \
  -o "$OUT/test_apps_middle" test_apps_middle.c ../yk_apps.c ../yk_apps_logic.c ../yk_ui_logic.c $WORDS_C $ACCENT_C -lm
"$OUT/test_apps_middle"
# yk_catalog.c's reads and writes on a partition in memory (stub_catalog/, B-038): icons and the comparison 4 KB at a
# time, checked as whole as before (a piece read wrong or flash broken: ESP_ERR_INVALID_CRC; a failed read: its error).
# And its write in one block no bigger than the catalog (Yay 0.3.10), nothing touched when there is none.
cc $ACCENT_I $WORDS_I -std=gnu11 -Wall -Wextra -Werror -O1 -I.. -I../include -Istub_catalog -Istub -o "$OUT/test_catalog_io" \
  test_catalog_io.c ../yk_catalog.c ../yk_apps_logic.c ../yk_ui_logic.c $WORDS_C $ACCENT_C -lm
"$OUT/test_catalog_io"
cc $ACCENT_I $WORDS_I -std=gnu11 -Wall -Wextra -Werror -O1 -I.. -I../include -Istub -o "$OUT/test_ring" test_ring.c ../yk_ring_logic.c \
  ../yk_apps_logic.c ../yk_ui_logic.c $WORDS_C $ACCENT_C -lm
"$OUT/test_ring"
cc $ACCENT_I $WORDS_I -std=gnu11 -Wall -Wextra -Werror -O1 -I.. -I../include -Istub -o "$OUT/test_more" test_more.c ../yk_more_logic.c \
  ../yk_apps_logic.c ../yk_ui_logic.c $WORDS_C $ACCENT_C -lm
"$OUT/test_more"
# yk_more.c itself, on draw buffers that are real (stub_more/, Yay 0.3.10): a page in colour short of PSRAM went on in one
# colour and drew into NULL (三号机 12-24). Every allocation of the page fails in turn, in colour, in one colour, and from
# one to the other; ASan alone: UBSan makes it three times as long (a minute), and finds nothing more.
cc $ACCENT_I $WORDS_I -std=gnu11 -Wall -Wextra -Werror -O2 -g -fsanitize=address -Istub_more -I.. -I../include \
  -I../../yaykit_board/include -o "$OUT/test_more_page" test_more_page.c ../yk_more_logic.c ../yk_apps_logic.c ../yk_ui_logic.c \
  $WORDS_C $ACCENT_C -lm
"$OUT/test_more_page"
cc $ACCENT_I $WORDS_I -std=gnu11 -Wall -Wextra -Werror -O1 -I.. -I../include -Istub -o "$OUT/test_sheet" test_sheet.c ../yk_sheet_logic.c \
  ../yk_apps_logic.c ../yk_ui_logic.c $WORDS_C $ACCENT_C -lm
"$OUT/test_sheet"
# The buddies' slots (Yay 0.1.18 4.9): their head, byte for byte 0.1.17's.
cc -std=gnu11 -Wall -Wextra -Werror -O1 -I../include -o "$OUT/test_buddy_slot" test_buddy_slot.c ../yk_buddy_slot.c
"$OUT/test_buddy_slot"
# A buddy's picture pack: every way of breaking its table, and each real one against its manifest and the rig: the
# mouths' three levels and the pose names. Nothing here writes a manifest: one that is out of date fails, here and on CI.
cc $ACCENT_I $WORDS_I -std=c11 -Wall -Wextra -Werror -O1 -I.. -I../include -Istub -o "$OUT/test_figure" test_figure.c ../yk_figure.c \
  ../yk_ui_logic.c $WORDS_C $ACCENT_C -lm
"$OUT/test_figure"
# Yay's picture cache (yk_yay.c itself, LVGL stubbed in stub_yay/): the home screen and the app ring's middle hang the
# same pack (0.1.18), and one's going must not take the other's picture. Which buddy a Yay is (yk_yay_buddy.c, kit
# 1.10): the user's by default in an extension. Built as Yay is (Pip from his pack, no buddy of its own accord) and as
# the other firmware are.
for BUILT in "-DYAY_ART_PACKED -UYK_YAY_BUDDY_DEFAULT" "-UYAY_ART_PACKED -DYK_YAY_BUDDY_DEFAULT" \
             "-UYAY_ART_PACKED -UYK_YAY_BUDDY_DEFAULT"; do
  # shellcheck disable=SC2086 # two flags in one
  cc $ACCENT_I $WORDS_I -std=gnu11 -Wall -Wextra -Werror -O1 $BUILT -Istub_yay -I.. -I../include -I../../../assets/yay -o "$OUT/test_yay" \
    test_yay.c ../yk_ui_logic.c ../yk_figure.c ../yk_buddy_slot.c $WORDS_C $ACCENT_C -lm
  "$OUT/test_yay"
done
YAYKIT=$(cd ../../../.. && pwd)
ROOT=$(cd "$YAYKIT/.." && pwd)
FIGURES="$YAYKIT/firmware/assets/figures"
python3 -I figure_manifest.py fresh "$FIGURES" "$ROOT"
HERE="$(uname -s | tr '[:upper:]' '[:lower:]')-$(uname -m)"
for MANIFEST in "$FIGURES"/*.json; do
  read -r FIGURE THEME FILE MADE_ON < <(python3 -I figure_manifest.py info "$MANIFEST")
  PACK="$YAYKIT/artifacts/figures/$FIGURE/$FILE"  # not in Git
  # Only the platform that made a pack makes it byte for byte. --check compares it with the manifest and fails on a
  # difference; --keep-pack leaves the pack, never the manifest.
  if [ ! -f "$PACK" ] && [ "$HERE" = "$MADE_ON" ] && [ -d "$YAYKIT/node_modules" ] && command -v pnpm >/dev/null; then
    (cd "$YAYKIT" && pnpm --silent art:pack "$FIGURE" --check --keep-pack >/dev/null)
  fi
  if [ -f "$PACK" ]; then
    python3 -I figure_manifest.py lines "$MANIFEST" "$ROOT/packages/yay-art/dist/rig-$FIGURE.json" "$PACK" |
      "$OUT/test_figure" "$PACK" "$FIGURE" "$THEME"
  elif [ -n "${CI:-}" ]; then
    echo "yk_figure: no $PACK on CI, where the real pack must be tested" >&2
    exit 1
  else
    echo "yk_figure: the real pack skipped: no $PACK (pnpm art:pack $FIGURE)"
  fi
done
cc -std=c11 -Wall -Wextra -Werror -O1 -I.. -I../include -o "$OUT/test_mark" test_mark.c ../yk_mark_fit.c -lm
python3 -I - ../../../../../design/tikpal/2026-11-01-brand-kit-v1/03-motion/state-spec.json <<'PY' | "$OUT/test_mark"
import json, sys
arrival = json.load(open(sys.argv[1]))["states"]["arrival"]
print("ms", arrival["ms"])
for track, keys in arrival["tracks"].items():
    for t, v in keys:
        print(track, t, v)
PY
rm -rf "$OUT"
