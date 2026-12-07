#!/bin/bash
# Paused or the same video frame again (src/assparado.h).
#   bash tests/assparado.sh
set -eu
cd "$(dirname "$0")/.."
DIR=$(mktemp -d "${TMPDIR:-/tmp}/nuvio-assparado.XXXXXX")
trap 'rm -rf "$DIR"' EXIT
cc -Isrc -O1 -Wall -Wextra -o "$DIR/t" tests/assparado.c -lm
"$DIR/t"
# The glue: assrender_desenhar decides "stopped" with it, not by counting calls.
grep -q 'parado = nv_ass_parado(&assParado, agora,' src/assrender.c || {
  echo "assparado: FAILED - assrender_desenhar does not use nv_ass_parado"; exit 1; }
if grep -q 'assParadoN' src/assrender.c; then
  echo "assparado: FAILED - the old call counter is back"; exit 1; fi
echo "assparado glue: ok"
