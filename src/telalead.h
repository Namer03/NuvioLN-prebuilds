// SCREEN LOOK-AHEAD FOR THE SUBTITLES (Android, 03/12/2026).
//
// The subtitle clock (relogio, fed by frame times since quadrorel.h) says
// where the picture is at a given moment. We used to ask it for NOW, while
// drawing; but what we draw reaches the screen a frame or two LATER (the
// compositor), and the video keeps moving meanwhile: the subtitles were that
// much behind the picture. NuvioTV avoids it by handing each subtitle image to
// Android with "show it with that video frame". We draw the whole app in one
// layer, so we do the other half: ask the clock for the moment our frame will
// really be on screen.
//
// How long that is gets MEASURED, not guessed: Android tells when each of our
// frames was actually shown (EGL_ANDROID_get_frame_timestamps, Android 8+, on
// TVs whose driver has it). Look-ahead = median of (shown - clock read) over
// the last frames, 0..NV_TELA_MAX_S. Without the measurement: 0, as before.
//
// Same switch as the frame clock (Style > Frame sync). The rules here are pure
// (tests/telalead.sh); the EGL part is telalead.c.
#ifndef NV_TELALEAD_H
#define NV_TELALEAD_H
#include <stdint.h>

#define NV_TELA_PEND        8      // frames waiting for their "shown" time
#define NV_TELA_JANELA      31     // measured delays kept (median)
#define NV_TELA_MIN         8      // fewer than this: no look-ahead yet
#define NV_TELA_MAX_S       0.150  // never look further ahead than this
#define NV_TELA_LIXO_S      0.500  // a delay above this is not a measurement

typedef struct {
  uint64_t id[NV_TELA_PEND];
  double   lido[NV_TELA_PEND];   // monotonic s when that frame read the clock
  int      nPend;
  double   atraso[NV_TELA_JANELA];
  int      n, prox;
} NvTelaLead;

// A frame about to be swapped: its id and when it read the clock.
static inline void nv_telalead_pendente(NvTelaLead *s, uint64_t id, double lido) {
  int i;
  if (s->nPend == NV_TELA_PEND) {   // oldest one never answered: drop it
    for (i = 1; i < NV_TELA_PEND; i++) { s->id[i - 1] = s->id[i]; s->lido[i - 1] = s->lido[i]; }
    s->nPend--;
  }
  s->id[s->nPend] = id; s->lido[s->nPend] = lido; s->nPend++;
}
static inline void nv_telalead_tirar(NvTelaLead *s, int i) {
  for (; i + 1 < s->nPend; i++) { s->id[i] = s->id[i + 1]; s->lido[i] = s->lido[i + 1]; }
  if (s->nPend) s->nPend--;
}
// Frame `i` of the pending list was shown at `mostrado` (monotonic s).
// 1 = kept as a measurement.
static inline int nv_telalead_mostrado(NvTelaLead *s, int i, double mostrado) {
  double d = mostrado - s->lido[i];
  nv_telalead_tirar(s, i);
  if (!(d >= 0.0 && d <= NV_TELA_LIXO_S)) return 0;
  s->atraso[s->prox] = d;
  s->prox = (s->prox + 1) % NV_TELA_JANELA;
  if (s->n < NV_TELA_JANELA) s->n++;
  return 1;
}
// The look-ahead in seconds (0 until NV_TELA_MIN measurements).
static inline double nv_telalead_valor(const NvTelaLead *s) {
  double v[NV_TELA_JANELA], m;
  int i, j, n = s->n;
  if (n < NV_TELA_MIN) return 0.0;
  for (i = 0; i < n; i++) {
    double x = s->atraso[i];
    for (j = i; j > 0 && v[j - 1] > x; j--) v[j] = v[j - 1];
    v[j] = x;
  }
  m = n % 2 ? v[n / 2] : (v[n / 2 - 1] + v[n / 2]) * 0.5;
  return m < 0.0 ? 0.0 : m > NV_TELA_MAX_S ? NV_TELA_MAX_S : m;
}

/* telalead.c (Android; elsewhere these do nothing and the look-ahead is 0). */
void   telalead_leitura(double agora);   // the subtitle clock was read now (monotonic s)
void   telalead_antes_troca(void);       // right before SDL_GL_SwapWindow, GL context current
void   telalead_esquecer(void);          // back in front: the surface may be new even with the same handle
double telalead_s(void);                 // current look-ahead, s
// For the log: 1 = the TV reports shown times, 0 = not (yet), -1 = it can't.
int    telalead_estado(int *amostras);
/* PINNED PRESENT (quadrotela.h, 07/12/2026). While drawing: this frame's
 * present time on the video's vsync grid and the video frame on screen then
 * (1 = pinned; the same answer for the whole frame). telalead_antes_troca
 * hands the time to Android; telalead_fim_quadro ends the frame. */
int    telalead_alvo(double agora, double *alvo, double *pts);
int    telalead_fixado(void);            // pinned this frame or within 0.5 s: keep vsync-paced swaps
void   telalead_fim_quadro(void);
void   telalead_pin_relatorio(unsigned *quadros, unsigned *tarde, double *leadMs, double *periodoMs, int *estado);

#endif
