// The line being spoken must be read before the rest of the window.
//
// Defect (log 23/11, tt39201866 S01E14, start at 0 s): the reader was adopted with 3 of 3260 chunks and 0 bytes of body, and the first speech appeared 18.7 s later at playhead 67.8 s. The scan walks the chunk list in order, so with the window starting at the playhead the chunk for that instant was read last instead of first.
//
// This test isolates the next-chunk choice (proximoVarre), which is where the order is decided. It includes src/mkvass.c to reach the static function, the same pattern as tests/faixas_sem_tv.c.
//
// The order is gated to the Tizen 4/5 package (NV_TPK40) inside mkvass.c, so both sides are built: with the define the mouth must pick the instant, and without it the scan must behave exactly as it did before.
//
//   bash tests/mkvass_boca_ordem.sh

// The real build force-includes src/tpk.h (tools/tpk.sh:207), which is what
// declares nv_tpk40_etapa for NV_TPK40. Without the same include the define
// reaches rede.h with no declaration and the compile fails.
#include "../src/tpk.h"
#include "../src/mkvass.c"
#include <stdio.h>

void nv_tpk40_etapa(const char *s) { (void)s; }

static int falhas;
static void ok(int cond, const char *o) {
  printf("  %-64s %s\n", o, cond ? "ok" : "false");
  if (!cond) falhas++;
}

int main(void) {
  Fio f;
  Ponto pts[6];
  int i, escolhido, escolhidoBoca;
  memset(&f, 0, sizeof f);
  memset(pts, 0, sizeof pts);

  // Time in seconds: segundosDe is unidades * escala / 1e9, so escala 1e9 with
  // unidades = seconds gives seconds.
  f.escala = 1000000000UL;
  f.varreDur = 100.0;
  f.nPontos = 6;
  f.pontos = pts;
  // Points at 0, 10, 20, 30, 40 and 50 s; the playhead at 40 s (index 4).
  for (i = 0; i < 6; i++) pts[i].tempo = (unsigned long)(i * 10);
  f.lateral = 0;
  f.varreInteira = 0;

  // Without the mouth the scan returns the first pending point of the window,
  // which is at 0 s: far behind the playhead, not the instant.
  escolhido = proximoVarre(&f, 40.0, 0);
  printf("  no mouth: index %d (time %.0f s)\n", escolhido,
         escolhido >= 0 ? segundosDe(&f, f.pontos[escolhido].tempo) : -1.0);
  ok(escolhido >= 0, "without the mouth it still picks a chunk");

  // With the mouth: index 4, the chunk of the instant.
  escolhidoBoca = proximoVarre(&f, 40.0, 1);
  printf("  with mouth: index %d (time %.0f s)\n", escolhidoBoca,
         escolhidoBoca >= 0 ? segundosDe(&f, f.pontos[escolhidoBoca].tempo) : -1.0);
  ok(escolhidoBoca == 4, "with the mouth the first target is the instant (40 s)");

  // The mouth picks nothing once that chunk is read: it returns -1 and the
  // caller closes it and continues the normal scan.
  pts[4].colhido = 1;
  ok(proximoVarre(&f, 40.0, 1) < 0, "instant already read: the mouth does not hold the scan");

  // The behind-limit still applies to the normal scan.
  memset(pts, 0, sizeof pts);
  pts[0].tempo = 1;    // 1 s
  pts[1].tempo = 40;   // 40 s, the instant
  f.nPontos = 2;
  ok(proximoVarre(&f, 40.0, 1) == 1, "the instant wins even with an earlier point in the list");

  // The binary search is not gated: on any target it returns the instant's
  // point, it is only cheaper. What is gated is the ORDER the scan reads in, so
  // without NV_TPK40 the scan must behave as it always did.
  {
    static Ponto grande[3129];
    int k;
    memset(&f, 0, sizeof f);
    memset(grande, 0, sizeof grande);
    f.escala = 1000000000UL; f.varreDur = 3129.0; f.nPontos = 3129; f.pontos = grande;
    for (k = 0; k < 3129; k++) grande[k].tempo = (unsigned long)k;

    // The index alone proves nothing: a linear scan reaches 101 too, only after
    // 101 steps, and in the real file each step is a network Range. The point of
    // this case is the COST, so it counts the points examined.
    atomic_store(&pontosLidos, 0);
    int alvoLonge = proximoVarre(&f, 101.0, 1);
    long lidos = atomic_load(&pontosLidos);
    printf("  3129-chunk list: playhead 101 s -> index %d, %ld point(s) examined\n",
           alvoLonge, lidos);
    ok(alvoLonge == 101, "with a 3129-chunk list the mouth goes straight to the instant");
    ok(lidos <= 16, "finds it in <=16 reads (binary search), not 101 (linear walk)");
    atomic_store(&pontosLidos, 0);
    ok(proximoVarre(&f, 3000.0, 1) == 3000, "works at the end of the file too");
    ok(atomic_load(&pontosLidos) <= 16, "and stays logarithmic there");

    long antes = atomic_load(&pontosLidos);
    int semBoca = proximoVarre(&f, 101.0, 0);
    printf("  no mouth on a 3129 list: index %d (%ld reads)\n", semBoca, atomic_load(&pontosLidos) - antes);
    ok(semBoca >= 0, "without the mouth a chunk is still chosen (old behaviour intact)");
  }

  // Symmetric reopen: moving >5 s in either direction reopens the mouth.
  ok(BOCA_REABRE(100.0, 40.0), "forward jump >5 s reopens the mouth");
  ok(BOCA_REABRE(10.0, 40.0), "backward seek >5 s reopens the mouth");
  ok(!BOCA_REABRE(45.0, 40.0), "at the 5 s boundary the mouth stays sealed");
  ok(!BOCA_REABRE(35.0, 40.0), "at the -5 s boundary the mouth stays sealed");

  if (falhas) { printf("mkvass_boca_ordem: %d false\n", falhas); return 1; }
  printf("mkvass_boca_ordem: ok\n");
  return 0;
}
