// THE VIDEO FRAME ON SCREEN, FOR THE SUBTITLES (Android, 07/12/2026).
//
// Owner's report (S21, Kaguya S03E02 slow pan, same on the .tpk): the sign
// "is early, goes away, comes back, and is not smooth". The cause is not
// libass (every frame rendered) and not the video's 3:2 cadence alone: the
// subtitle clock (relogio.c) is a SMOOTH line, so libass got a new time on
// every screen refresh (60 or 120 Hz) and moved the sign every refresh, while
// the picture under it moves only 23.976 times a second, held 3 then 2
// refreshes at 60 Hz. Between two video frames the sign ran ahead of the
// picture, then the picture caught up: early, gone, back.
//
// mpv never has this: it renders the subtitles AT the video frame's time and
// shows both together (display-resample + interpolation then smooths the
// cadence for both). We cannot hand Android a subtitle image per video frame,
// but Media3 tells us, for every frame, its time in the video and the moment
// it goes on screen (nativeQuadro). So for the moment OUR frame goes on screen
// (now + screen look-ahead, telalead.h) we pick the newest video frame already
// released by then, and draw the subtitle at THAT frame's time. The sign then
// moves exactly when the picture moves, on whatever cadence the screen runs.
//
// Media3's release time is the vsync minus 80 % of a vsync (its
// VideoFrameReleaseHelper), so "released by then" with no slack is correct at
// 60 and 120 Hz alike: a frame shown at vsync V has release V - 0.8T, picked
// for V and not for V - T.
//
// Fallback: no frame within NV_QTELA_VELHO_S of that moment (pause,
// buffering, tunneling, frame sync off) = 0, and the smooth clock is used, as
// before. Pure, no SDL, so tests/quadrotela.sh drives it on the PC.
#ifndef NV_QUADROTELA_H
#define NV_QUADROTELA_H
#include <math.h>

#define NV_QTELA_N        48      // ~2 s at 24 fps; the picker needs ~3
#define NV_QTELA_VELHO_S  0.25    // newest released frame older than this: none
#define NV_QTELA_SALTO_S  1.0     // pts forward jump bigger than this: new place

typedef struct {
  double pts[NV_QTELA_N], rel[NV_QTELA_N];   // video s, monotonic s
  int n, prox;
} NvQuadroTela;

static inline void nv_qtela_zerar(NvQuadroTela *q) { q->n = q->prox = 0; }

// One frame from the frame listener (in order). A pts that goes back or jumps
// far ahead, or a release time that goes back, is a new place (seek, track
// switch): the frames from before no longer describe the screen.
static inline void nv_qtela_por(NvQuadroTela *q, double pts, double rel) {
  if (!isfinite(pts) || !isfinite(rel) || pts < 0.0) return;
  if (q->n) {
    int u = (q->prox + NV_QTELA_N - 1) % NV_QTELA_N;
    if (pts <= q->pts[u] - 0.0005 || pts > q->pts[u] + NV_QTELA_SALTO_S || rel < q->rel[u] - 0.0005)
      q->n = q->prox = 0;
  }
  q->pts[q->prox] = pts; q->rel[q->prox] = rel;
  q->prox = (q->prox + 1) % NV_QTELA_N;
  if (q->n < NV_QTELA_N) q->n++;
}

// The time of the video frame on screen at `quando` (monotonic s): the newest
// frame released at or before it. 1 = found.
static inline int nv_qtela_na_tela(const NvQuadroTela *q, double quando, double *pts) {
  int i, melhor = -1;
  for (i = 0; i < q->n; i++)
    if (q->rel[i] <= quando && (melhor < 0 || q->rel[i] > q->rel[melhor])) melhor = i;
  if (melhor < 0 || quando - q->rel[melhor] > NV_QTELA_VELHO_S) return 0;
  *pts = q->pts[melhor];
  return 1;
}

// Frame rate from the frames themselves (median pts step), for the libass
// frame grid when the file says none. 0 = not enough frames yet.
static inline double nv_qtela_fps(const NvQuadroTela *q) {
  double d[NV_QTELA_N], m;
  int i, j, k = 0;
  if (q->n < 9) return 0.0;
  for (i = 1; i < q->n; i++) {
    int a = (q->prox - q->n + i - 1 + 2 * NV_QTELA_N) % NV_QTELA_N, b = (a + 1) % NV_QTELA_N;
    double x = q->pts[b] - q->pts[a];
    if (!(x > 0.004 && x < 0.2)) continue;   // 5..250 fps
    for (j = k; j > 0 && d[j - 1] > x; j--) d[j] = d[j - 1];
    d[j] = x; k++;
  }
  if (k < 8) return 0.0;
  m = k % 2 ? d[k / 2] : (d[k / 2 - 1] + d[k / 2]) * 0.5;
  return 1.0 / m;
}

#endif
