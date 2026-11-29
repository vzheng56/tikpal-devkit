#!/usr/bin/env bash
# Host tests for the pure C parts of yaykit_audio (no ESP-IDF needed).
set -euo pipefail
cd "$(dirname "$0")"
OUT=$(mktemp -d)
trap 'rm -rf "$OUT"' EXIT
cc -std=c11 -Wall -Wextra -Werror -O2 -o "$OUT/test_audio" test_audio.c ../yk_dsp.c ../yk_fe.c ../yk_srmodels.c ../yk_onset.c -lm
"$OUT/test_audio"
cc -std=c11 -Wall -Wextra -Werror -O2 -o "$OUT/test_mic_board" test_mic_board.c ../yk_mic_board.c ../yk_dsp.c ../yk_fe.c -lm
"$OUT/test_mic_board"
cc -std=c11 -Wall -Wextra -Werror -O1 -o "$OUT/test_mic_keep" test_mic_keep.c ../yk_mic_keep.c
"$OUT/test_mic_keep"
cc -std=c11 -Wall -Wextra -Werror -O1 -o "$OUT/test_ptt" test_ptt.c ../yk_ptt.c
"$OUT/test_ptt"
cc -std=c11 -Wall -Wextra -Werror -O1 -o "$OUT/test_retry" test_retry.c ../yk_retry.c
"$OUT/test_retry"
rm -rf "$OUT"
