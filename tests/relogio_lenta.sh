#!/bin/bash
# The .tpk subtitle clock leaves slow position reads out (src/relogio.c REL_INC_BOA).
#   bash tests/relogio_lenta.sh
set -eu
cd "$(dirname "$0")/.."
DIR=$(mktemp -d "${TMPDIR:-/tmp}/nuvio-relogio-lenta.XXXXXX")
trap 'rm -rf "$DIR"' EXIT
cc -Isrc -O1 -Wall -Wextra -o "$DIR/t" tests/relogio_lenta.c src/relogio.c -lm
"$DIR/t"
