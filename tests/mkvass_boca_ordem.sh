#!/bin/bash
# Verify the scan picks the playhead's cluster first in instant-first mode.
# Includes src/mkvass.c to reach static proximoVarre and checks the NV_TPK40
# gate and seal-fallback shape with the preprocessor.
#   bash tests/mkvass_boca_ordem.sh
set -eu
cd "$(dirname "$0")/.."
DIR=$(mktemp -d "${TMPDIR:-/tmp}/nuvio-boca-ordem.XXXXXX")
trap 'rm -rf "$DIR"' EXIT
# The scan ordering is gated to the Tizen 4/5 package (src/mkvass.c), so the test
# builds with the same define the package uses. A second binary without it must
# still pass: that is the old ordering, untouched.
# -lm: llround comes from tempoSrt/tempoAss.
# -lz: mkvass.c inflates compressed subtitle blocks (inflarBloco). Every other
# test that compiles mkvass.c links it; this one did not, so it never got past
# the linker and none of its assertions had ever run.
# -DNV_TPK -include src/tpk.h is what the real build does (tools/tpk.sh:207), and
# it is not cosmetic: NV_TPK40 makes rede.c call nv_tpk40_etapa, and tpk.h only
# declares it when both NV_TPK and NV_TPK40 are set. Setting NV_TPK40 alone leaves
# rede.c with an implicit declaration and the compile fails.
cc -Isrc -I/usr/include/SDL2 -O1 -Wall -Wno-deprecated-declarations \
  -DMKVASS_RANGES_POR_SEG=1000 -DNV_TPK -DNV_TPK40 -include src/tpk.h \
  tests/mkvass_boca_ordem.c src/fontefamilias.c src/imgsub.c src/pgs.c \
  src/legenda.c src/asssinais.c tests/mkvass_i18n.c src/assrender.c src/assperf.c \
  src/rede.c src/redeurl.c src/dados.c src/mkv.c \
  -o "$DIR/test" -lpthread -lm -lz
mkdir "$DIR/dados"
NUVIO_DADOS="$DIR/dados" "$DIR/test"

# The ORDERING is gated to the 4/5 package, and that is a preprocessor fact the
# test can check directly: the line that turns the mouth on must exist only when
# NV_TPK40 is set. varrerLaco itself needs a live collector and network, so this
# is the honest proof of the gate rather than a loop that cannot be driven here.
# grep -c exits 1 on zero matches, and `set -e` would abort right there: the
# expected result for the 6+ build IS zero. `|| true` is what makes the check
# able to report a leak instead of dying before it.
n40=$(cc -Isrc -DNV_TPK -DNV_TPK40 -include src/tpk.h -E src/mkvass.c 2>/dev/null | grep -c 'int boca = !f->bocaSelada' || true)
n6=$(cc -Isrc -DNV_TPK -include src/tpk.h -E src/mkvass.c 2>/dev/null | grep -c 'int boca = !f->bocaSelada' || true)
printf "  gate: ordering present with NV_TPK40=%s, without=%s\n" "$n40" "$n6"
[ "$n40" = 1 ] || { echo "mkvass_boca_ordem: FAILED - the ordering is missing from the 4/5 build"; exit 1; }
[ "$n6" = 0 ] || { echo "mkvass_boca_ordem: FAILED - the ordering leaked into a non-4/5 build"; exit 1; }
# THE SEAL MUST MOVE THE MARK AND FALL BACK IN THE SAME PASS. Without it the mouth
# reopened on the next iteration, found -1 again and slept 250 ms, so the normal scan
# never got a turn: measured 10 of 10 idle passes between 6.0 and 8.25 s with chunks
# 21 to 99 unread. A preprocessor check is enough because varrerLaco needs a live
# collector and a network; what must not regress is the shape of the three statements.
nfb=$(cc -Isrc -DNV_TPK -DNV_TPK40 -include src/tpk.h -E src/mkvass.c 2>/dev/null | grep -c 'f->bocaPos = pos' || true)
nsm=$(cc -Isrc -DNV_TPK -DNV_TPK40 -include src/tpk.h -E src/mkvass.c 2>/dev/null | grep -c 'i = proximoVarre(f, pos, 0)' || true)
# Two sites move the mark: the successful scan (pre-existing) and the fallback (new).
printf "  fallback: mark-move sites=%s, normal scan re-queried=%s\n" "$nfb" "$nsm"
[ "$nfb" -ge 2 ] || { echo "mkvass_boca_ordem: FAILED - the fallback does not move the mark"; exit 1; }
[ "$nsm" = 1 ] || { echo "mkvass_boca_ordem: FAILED - sealing does not fall back to the normal scan"; exit 1; }
echo "mkvass_boca_ordem gate: ok"
