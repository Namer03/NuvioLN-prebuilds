// tests/quadrotela.sh: the video frame on screen, for the subtitles (src/quadrotela.h).
#include <stdio.h>
#include <math.h>
#include "quadrotela.h"
#include "relogio.h"

static int falhas;
#define CHECA(c, ...) do { if (!(c)) { falhas++; printf("FAILED: " __VA_ARGS__); printf("\n"); } } while (0)

/* One pan at `hz`: 23.976 fps video, Media3 releases each frame at the first
 * vsync at or after its due time, minus 80 % of a vsync. Our frame shows at
 * every vsync. Returns how many of our frames had a subtitle time from a
 * different video frame than the one on screen; `suave` = the old smooth
 * clock (relogio.c fed the same frames), else quadrotela.h. */
static int sozinho;   // last run: our frames where the sign moved and the picture did not
static int errados(double hz, int suave, int *total) {
  const double fps = 24000.0 / 1001.0, T = 1.0 / hz, t0 = 100.0;
  NvQuadroTela q; Relogio r;
  int k = 0, v, erros = 0;
  double ptsAnt = -1, telaAnt = -1;
  sozinho = 0;
  nv_qtela_zerar(&q); relogio_zerar(&r);
  *total = 0;
  for (v = 0; v < (int)(hz * 4); v++) {
    double V = t0 + v * T, pts, tela;
    /* Media3 queues ~2 frames ahead: feed every frame due before V + 2/fps. */
    while (k / fps <= v * T + 2.0 / fps) {
      double due = t0 + k / fps;
      double vs = t0 + ceil((due - t0) / T - 1e-9) * T;   // first vsync >= due
      nv_qtela_por(&q, k / fps, vs - 0.8 * T);
      relogio_amostra_carimbo(&r, k / fps, vs - 0.8 * T, 0, 1);
      k++;
    }
    /* What is really on screen at V: the newest frame whose vsync <= V. */
    tela = floor((v * T + 1e-9) * fps) / fps;
    { double vsTela = ceil(tela * hz - 1e-9) * T;   // its first vsync
      if (vsTela > v * T + 1e-9) tela -= 1.0 / fps; }
    if (v < 10) continue;   // let the clock settle
    (*total)++;
    if (suave) pts = relogio_ler(&r, V);
    else if (!nv_qtela_na_tela(&q, V, &pts)) { erros++; continue; }
    /* The same video frame = within half a frame of its pts, on the grid. */
    if (floor(pts * fps + 0.02) != floor(tela * fps + 0.02)) erros++;
    if (ptsAnt >= 0 && pts != ptsAnt && tela == telaAnt) sozinho++;
    ptsAnt = pts; telaAnt = tela;
  }
  return erros;
}

int main(void) {
  int n, e;
  /* 60 Hz, 3:2 cadence: the reported case. */
  e = errados(60.0, 0, &n);
  CHECA(e == 0, "60 Hz: %d of %d frames drew the subtitle of another video frame", e, n);
  printf("60 Hz 3:2  locked: %d/%d wrong;", e, n);
  CHECA(sozinho == 0, "60 Hz: the sign moved %d times without the picture", sozinho);
  e = errados(60.0, 1, &n);
  printf(" old smooth clock: %d/%d off the picture, sign moved alone %d times\n", e, n, sozinho);
  CHECA(e > n / 10, "60 Hz: the smooth clock should show the bug (%d/%d)", e, n);
  /* 120 Hz (S21), 5:5. */
  e = errados(120.0, 0, &n);
  CHECA(e == 0, "120 Hz: %d of %d frames drew the subtitle of another video frame", e, n);
  CHECA(sozinho == 0, "120 Hz: the sign moved %d times without the picture", sozinho);
  printf("120 Hz 5:5 locked: %d/%d wrong;", e, n);
  e = errados(120.0, 1, &n);
  printf(" old smooth clock: %d/%d off the picture, sign moved alone %d times\n", e, n, sozinho);
  CHECA(sozinho > n / 2, "120 Hz: the smooth clock should move the sign between frames (%d)", sozinho);
  /* 50 Hz TV-like. */
  e = errados(50.0, 0, &n);
  CHECA(e == 0, "50 Hz: %d of %d wrong", e, n);

  { NvQuadroTela q; double p; int i;
    nv_qtela_zerar(&q);
    CHECA(!nv_qtela_na_tela(&q, 1.0, &p), "empty: no frame");
    for (i = 0; i < 30; i++) nv_qtela_por(&q, 10.0 + i / 24.0, 50.0 + i / 24.0);
    CHECA(fabs(nv_qtela_fps(&q) - 24.0) < 0.01, "fps measured %.3f, want 24", nv_qtela_fps(&q));
    CHECA(nv_qtela_na_tela(&q, 50.0 + 5.5 / 24.0, &p) && fabs(p - (10.0 + 5 / 24.0)) < 1e-9, "picks frame 5");
    CHECA(!nv_qtela_na_tela(&q, 49.99, &p), "before every frame: none");
    /* Paused: frames stopped, the smooth clock takes over. */
    CHECA(!nv_qtela_na_tela(&q, 50.0 + 29 / 24.0 + 0.30, &p), "stale frames: none");
    /* Seek back: the old frames are gone. */
    nv_qtela_por(&q, 3.0, 52.0);
    CHECA(q.n == 1, "seek back clears (%d left)", q.n);
    CHECA(nv_qtela_na_tela(&q, 52.01, &p) && p == 3.0, "after the seek: the new frame");
    /* Seek forward far: cleared too. */
    nv_qtela_por(&q, 3.0 + 1 / 24.0, 52.04);
    nv_qtela_por(&q, 40.0, 52.08);
    CHECA(q.n == 1, "seek forward clears (%d left)", q.n);
    CHECA(nv_qtela_fps(&q) == 0.0, "fps needs frames");
    nv_qtela_por(&q, NAN, 1.0);
    CHECA(q.n == 1, "NaN ignored"); }

  if (falhas) { printf("quadrotela: %d FAILED\n", falhas); return 1; }
  printf("quadrotela: ok\n");
  return 0;
}
