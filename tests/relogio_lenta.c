// tests/relogio_lenta.sh: the .tpk subtitle clock with TV-like position reads.
// position readings, and count 60 Hz refreshes where the sign's frame (mid-frame
// grid) differs from the picture's frame, with the best constant picture sync.
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include "relogio.h"

static double rnd(void) { return rand() / (RAND_MAX + 1.0); }
static double durQuery(int perfil) {
  double x = rnd();
  if (perfil == 0) return 0.010 + 0.020 * rnd();                    // fast, steady
  if (x < 0.70) return 0.015 + 0.025 * rnd();                       // log: avg 73, max 774
  if (x < 0.95) return 0.040 + 0.110 * rnd();
  return 0.150 + 0.450 * rnd();
}
/* modo: 0 continuous ms, 1 stepped per video frame, 2 stepped per 1024/48k audio frame */
static int posTv(double V, int modo, double fps) {
  if (modo == 1) V = floor(V * fps) / fps;
  if (modo == 2) V = floor(V / (1024.0 / 48000.0)) * (1024.0 / 48000.0);
  return (int)floor(V * 1000.0);
}

#define NV 3600   /* 60 s at 60 Hz */
static double relog[NV], verd[NV];

/* novo: the query time reaches the clock (slow reads left out); 0 = as before */
static void rodar(int modo, int perfil, int novo, int *melhorErros, int *melhorC, int *viradas)   /* viradas = judder hitches at the best sync */ {
  const double fps = 24000.0 / 1001.0, T = 1.0 / 60.0;
  Relogio r; double tPoll = 0.0;
  int v, c;
  relogio_zerar(&r);
  srand(1234);
  for (v = 0; v < NV; v++) {
    double t = 1.0 + v * T;
    while (tPoll <= t) {   /* polls that finished before this refresh */
      double d = durQuery(perfil), u = tPoll + d * rnd(), meio = tPoll + d / 2;
      relogio_amostra_carimbo(&r, posTv(u, modo, fps) / 1000.0, meio, novo ? d / 2 : 0.0, 1);
      tPoll += d + 0.040;
    }
    { double x = relogio_ler(&r, t);
      relog[v] = x; verd[v] = t; }
  }
  *melhorErros = NV; *melhorC = 0; *viradas = 0;
  for (c = -80; c <= 80; c++) {
    int e = 0, vir = 0, segura = 0;
    double sinalAnt = -1;
    for (v = 600; v < NV; v++) {
      long long ms = llround((relog[v] - c / 1000.0) * 1000.0);
      double sinal = floor((double)ms * fps / 1000.0 + 0.02);
      double tela = floor(verd[v] * fps + 1e-9);
      int errado = sinal != tela;
      e += errado;
      /* judder: the sign held 1 or 4+ refreshes, or a frame skipped or repeated back */
      if (sinalAnt >= 0) {
        if (sinal == sinalAnt) segura++;
        else { if (sinal - sinalAnt != 1 || segura + 1 < 2 || segura + 1 > 3) vir++; segura = 0; }
      }
      sinalAnt = sinal;
    }
    if (e < *melhorErros) { *melhorErros = e; *melhorC = c; *viradas = vir; }
  }
}

int main(void) {
  static const char *modos[] = { "continuous", "per video frame", "per audio frame" };
  int m, falhas = 0;
  for (m = 0; m < 3; m++) {
    int e, c, h, e2, c2, h2, ef, cf, hf;
    rodar(m, 1, 0, &e, &c, &h);
    rodar(m, 1, 1, &e2, &c2, &h2);
    rodar(m, 0, 1, &ef, &cf, &hf);   /* fast reads */
    printf("%-16s TV-like reads: judder hitches in 50 s %3d -> %3d (fast reads %d); sign on another frame %4d/3000 -> %4d\n",
           modos[m], h, h2, hf, e, e2);
    if (!(h2 * 4 < h)) { printf("FAILED: %s: the sign's rhythm is still uneven\n", modos[m]); falhas++; }
    if (e2 > e) { printf("FAILED: %s: further off the picture than before\n", modos[m]); falhas++; }
  }
  if (falhas) { printf("relogio_lenta: FAILED\n"); return 1; }
  printf("relogio_lenta: ok\n");
  return 0;
}
