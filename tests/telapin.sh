#!/bin/bash
# Pinned present for the subtitles (src/quadrotela.h, src/telalead.c).
#   bash tests/telapin.sh
set -eu
cd "$(dirname "$0")/.."
DIR=$(mktemp -d "${TMPDIR:-/tmp}/nuvio-telapin.XXXXXX")
trap 'rm -rf "$DIR"' EXIT
cc -Isrc -O1 -Wall -Wextra -o "$DIR/t" tests/telapin.c -lm
"$DIR/t"
# The glue: the present time goes to Android right before the swap, pinned
# frames are vsync-paced, and the subtitle is drawn at the pinned frame.
grep -q 'poeTempo(d, s, (NvEglNs)(pinAlvo \* 1e9 + 0.5))' src/telalead.c || {
  echo "telapin: FAILED - no eglPresentationTimeANDROID before the swap"; exit 1; }
grep -q 'telalead_fixado()) playerClockUi = 0' src/main.c || {
  echo "telapin: FAILED - pinned frames not vsync-paced"; exit 1; }
grep -q 'telalead_fim_quadro()' src/main.c || {
  echo "telapin: FAILED - the pinned time is not cleared per frame"; exit 1; }
grep -q 'telalead_alvo(agora, &alvo, &q)' src/player.c || {
  echo "telapin: FAILED - posLegenda does not draw the pinned frame"; exit 1; }
echo "telapin glue: ok"
