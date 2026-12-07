// tests/telapin.sh: pinned present for the subtitles (src/quadrotela.h, PINNED PRESENT).
//
// A pan on the S21: 23.976 fps video, Media3 releases each frame at the vsync
// closest to its due time minus 80 % of a vsync and hands it to us 35-50 ms
// before that. SurfaceFlinger flips a layer at a vsync V when its buffer was
// queued by the vsync before (+2 ms) and its present time, if any, is <= V.
// Every vsync we compare the video frame on screen with the video frame our
// layer's subtitle was drawn for.
//
//   before: frames paced by the 16 ms sleep, unpinned, the subtitle at the
//           frame on screen at now + look-ahead (the measured median delay);
//   after:  vsync-paced, each frame pinned to a time on the release grid, the
//           subtitle at the frame on screen then.
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include "quadrotela.h"

static int falhas;
#define CHECA(c, ...) do { if (!(c)) { falhas++; printf("FAILED: " __VA_ARGS__); printf("\n"); } } while (0)

static unsigned semente;
static double rnd(void) { semente = semente * 1103515245u + 12345u; return ((semente >> 8) & 0xFFFFFF) / 16777216.0; }

#define NF 1200      // video frames (50 s)
#define NB 8000      // our frames
static double relF[NF], conhF[NF];

typedef struct { double fila, alvo, pts; } Buf;
static Buf buf[NB];

/* Vsync at which SurfaceFlinger shows buffer b (first V with queue time
 * <= V - P + 2 ms and alvo <= V). */
static double mostradoEm(const Buf *b, double t0, double P) {
  double V = t0 + ceil((b->fila + P - 0.002 - t0) / P - 1e-9) * P;
  if (b->alvo > 0.0) {
    double Va = t0 + ceil((b->alvo - t0) / P - 1e-9) * P;
    if (Va > V) V = Va;
  }
  return V;
}

/* Returns the vsyncs (of `total`) where the sign was of another video frame. */
static int rodar(double hz, int fixado, double leadS, int *total, int *tardes) {
  const double fps = 24000.0 / 1001.0, P = 1.0 / hz, t0 = 1000.0;
  NvQuadroTela q;
  int k, nb = 0, kf = 0, erros = 0, j;
  double agora = t0 + 0.5, olhar = 0.0;
  nv_qtela_zerar(&q);
  *total = 0; *tardes = 0;
  for (k = 0; k < NF; k++) {
    double ideal = t0 + 0.3 + k / fps + 0.0037;
    double vs = t0 + floor((ideal - t0) / P + 0.5) * P;
    relF[k] = vs - 0.8 * P;
    conhF[k] = relF[k] - (0.035 + 0.015 * rnd());
  }
  /* "before": the measured look-ahead = median (shown - read), learned from
   * a first pass; here its long-run mean, which is what the median settles to. */
  if (!fixado) olhar = leadS;
  while (nb < NB && agora < relF[NF - 1] - 0.2) {
    double d = rnd() < 0.03 ? 0.015 + 0.015 * rnd() : 0.002 + 0.006 * rnd();
    Buf *b = &buf[nb];
    while (kf < NF && conhF[kf] <= agora) { nv_qtela_por(&q, kf / fps, relF[kf]); kf++; }
    b->alvo = 0.0; b->pts = -1.0;
    if (fixado) {
      double p0, r0;
      if (nv_qtela_ultimo(&q, &p0, &r0) && nv_qtela_na_grade(&q, P)) {
        b->alvo = nv_pin_alvo(r0, agora + leadS, P);
        if (!nv_qtela_no_alvo(&q, b->alvo, P, &b->pts)) b->alvo = 0.0;
      }
    } else {
      double p;
      if (nv_qtela_na_tela(&q, agora + olhar, &p)) b->pts = p;
    }
    b->fila = agora + d;
    nb++;
    if (fixado) {
      /* vsync-paced: the next frame starts when a buffer frees, just after
       * the next vsync (or when this one is done, if it ran over). */
      double Vn = t0 + ceil((agora - t0) / P + 1e-9) * P + 0.0005 + 0.0015 * rnd();
      agora = b->fila + 0.0003 > Vn ? b->fila + 0.0003 : Vn;
    } else {
      /* 16 ms limiter on SDL_GetTicks (whole ms) + SDL_Delay overshoot. */
      double fim = b->fila;
      double passou = floor((fim - agora) * 1000.0);
      double espera = passou < 16.0 ? (16.0 - passou) / 1000.0 + 0.0002 + 0.0008 * rnd() : 0.0;
      agora = fim + espera;
    }
  }
  /* Every vsync: the newest of our buffers shown by then vs the video. */
  { int ib = 0, atual = -1;
    double V;
    double *em = malloc(sizeof(double) * nb);
    for (j = 0; j < nb; j++) em[j] = mostradoEm(&buf[j], t0, P);
    for (V = t0 + 3.0; V < relF[NF - 1] - 0.5; V += P) {
      int kv = 0, b;
      double tela;
      for (b = ib; b < nb && buf[b].fila < V; b++)
        if (em[b] <= V + 1e-9 && (atual < 0 || em[b] >= em[atual])) atual = b;
      while (ib < nb && buf[ib].fila < V - 1.0) ib++;
      while (kv + 1 < NF && relF[kv + 1] <= V - 0.1 * P) kv++;
      tela = kv / fps;
      if (atual < 0 || buf[atual].pts < 0) continue;
      (*total)++;
      if (floor(buf[atual].pts * fps + 0.02) != floor(tela * fps + 0.02)) erros++;
      if (buf[atual].alvo > 0.0 && em[atual] > buf[atual].alvo + P + 1e-9 && fabs(em[atual] - V) < 1e-9) (*tardes)++;
    }
    free(em); }
  return erros;
}

int main(void) {
  static const double hzs[] = { 60.0, 120.0 };
  int i;
  for (i = 0; i < 2; i++) {
    double hz = hzs[i], P = 1.0 / hz, melhorAntes = 1e9;
    int n, e, t, ea, na, la;
    /* before: best fixed look-ahead it could have found (scan 0..80 ms). */
    for (la = 0; la <= 80; la += 2) {
      semente = 7; ea = rodar(hz, 0, la / 1000.0, &na, &t);
      if (ea < melhorAntes) melhorAntes = ea;
    }
    semente = 7; ea = rodar(hz, 0, 0.041, &na, &t);
    semente = 7; e = rodar(hz, 1, nv_pin_lead(P), &n, &t);
    printf("%3.0f Hz: before (16 ms sleep, look-ahead 41 ms) %d/%d vsyncs on another frame (best look-ahead: %.0f) | pinned: %d/%d (%d late swaps)\n",
           hz, ea, na, melhorAntes, e, n, t);
    CHECA(e * 50 < n, "%.0f Hz pinned: %d/%d vsyncs off", hz, e, n);
    CHECA(e * 4 < melhorAntes, "%.0f Hz pinned (%d) should beat any look-ahead (%.0f)", hz, e, melhorAntes);
  }

  { NvQuadroTela q; double p, a; int k;
    const double P = 1.0 / 60.0;
    nv_qtela_zerar(&q);
    CHECA(!nv_qtela_na_grade(&q, P), "empty ring: no grid");
    /* 3:2 at 60 Hz: steps of 3 and 2 vsyncs. */
    for (k = 0; k < 12; k++) nv_qtela_por(&q, k / 24.0, 10.0 + (k * 5 / 2) * P + (k % 2 ? 0 : 0));
    CHECA(nv_qtela_na_grade(&q, P), "3:2 sits on the 60 Hz grid");
    CHECA(!nv_qtela_na_grade(&q, 1.0 / 50.0), "3:2 at 60 Hz is not on a 50 Hz grid");
    /* target on the release phase, never before `desde` */
    a = nv_pin_alvo(10.0, 10.05, P);
    CHECA(a >= 10.05 && a < 10.05 + P && fabs(fmod(a - 10.0 + 1e-9, P)) < 1e-6, "pin target %.6f", a);
    CHECA(nv_pin_alvo(10.0, 10.0 + 2 * P, P) == 10.0 + 2 * P, "on the grid already: itself");
    /* frame on screen at a target past the newest known frame: predicted */
    { double r0 = 0, p0 = -1; nv_qtela_ultimo(&q, &p0, &r0);
      CHECA(nv_qtela_no_alvo(&q, r0, P, &p) && p == p0, "at the newest release: the newest frame");
      CHECA(nv_qtela_no_alvo(&q, r0 + 4 * P, P, &p) && fabs(p - (p0 + 1 / 24.0)) < 1e-9,
            "a frame and a vsync later: the next frame (%.4f)", p);
      CHECA(nv_qtela_no_alvo(&q, r0 + 2 * P, P, &p) && p == p0, "unsure: the known frame"); }
  }

  if (falhas) { printf("telapin: %d FAILED\n", falhas); return 1; }
  printf("telapin: ok\n");
  return 0;
}
