#!/bin/bash
# Subtitles locked to the video frame on screen (src/quadrotela.h).
#   bash tests/quadrotela.sh
set -eu
cd "$(dirname "$0")/.."
DIR=$(mktemp -d "${TMPDIR:-/tmp}/nuvio-quadrotela.XXXXXX")
trap 'rm -rf "$DIR"' EXIT
cc -Isrc -O1 -Wall -Wextra -o "$DIR/t" tests/quadrotela.c src/relogio.c -lm
"$DIR/t"
# The glue: frames go into the ring, the subtitle clock asks it, and Android
# and webOS give libass the frame grid like the .tpk.
grep -q 'nv_qtela_por(&quadroTela, pts, releaseNs / 1e9)' src/video_android.c || {
  echo "quadrotela: FAILED - nativeQuadro does not keep the frames"; exit 1; }
grep -q 'video_quadro_na_tela(agora, &q)' src/player.c || {
  echo "quadrotela: FAILED - posLegenda does not use the frame on screen"; exit 1; }
grep -q 'assrender_definir_fps(video_fps_legenda())' src/player.c || {
  echo "quadrotela: FAILED - no frame grid on Android/webOS"; exit 1; }
echo "quadrotela glue: ok"
