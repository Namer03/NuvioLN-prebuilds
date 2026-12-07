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

/* PINNED PRESENT (owner 07/12/2026, S21: "wtf is even the difference"; target
 * NuvioMobile cmp-rewrite, nuvio-libass AssSubtitleSurfaceView). Guessing when
 * our frame reaches the screen (telalead.h) still left the sign a refresh
 * early or late: the measured delay wandered 14..64 ms, and with anything
 * drawn over the video our frames were paced by a 16 ms sleep, not the
 * screen. nuvio-libass gives every subtitle swap the video frame's own
 * release time (eglPresentationTimeANDROID), so SurfaceFlinger flips both
 * layers on the SAME vsync. We do that for the whole app layer: each frame
 * gets a present time on the video's release grid (Media3 releases at
 * vsync - 0.8 vsync, so a time with that phase lands in the same vsync as a
 * frame released then), and the subtitle is drawn at the frame on screen at
 * that time. */

static inline double nv_qtela_fps(const NvQuadroTela *q);

// The newest frame in the ring. 1 = there is one.
static inline int nv_qtela_ultimo(const NvQuadroTela *q, double *pts, double *rel) {
  int u;
  if (!q->n) return 0;
  u = (q->prox + NV_QTELA_N - 1) % NV_QTELA_N;
  *pts = q->pts[u]; *rel = q->rel[u];
  return 1;
}

// How far ahead of now a frame is pinned: one vsync + 6 ms (draw and swap),
// at least 20 ms (at 120 Hz one vsync is 8 ms and a slow frame missed it).
// Media3 hands frames over 35-50 ms early, so the frame at the target is
// known. telalead.c raises it after late swaps.
static inline double nv_pin_lead(double periodo) {
  double l = periodo + 0.006;
  return l < 0.020 ? 0.020 : l;
}

// First instant >= `desde` on the grid of `periodo` through the release `rel`.
static inline double nv_pin_alvo(double rel, double desde, double periodo) {
  return rel + ceil((desde - rel) / periodo - 1e-6) * periodo;
}

// Do the releases sit on a vsync grid of `periodo` (s)? Each step between
// two releases is a whole number of vsyncs, within 1.5 ms (median). A wrong
// period would pin frames to the wrong vsync: then nothing is pinned.
static inline int nv_qtela_na_grade(const NvQuadroTela *q, double periodo) {
  double r[NV_QTELA_N];
  int i, j, k = 0;
  if (!(periodo > 0.003 && periodo < 0.05) || q->n < 6) return 0;
  for (i = 1; i < q->n; i++) {
    int a = (q->prox - q->n + i - 1 + 2 * NV_QTELA_N) % NV_QTELA_N, b = (a + 1) % NV_QTELA_N;
    double d = q->rel[b] - q->rel[a], x;
    if (!(d > 0.0 && d < 0.5)) continue;
    x = fabs(d - floor(d / periodo + 0.5) * periodo);
    for (j = k; j > 0 && r[j - 1] > x; j--) r[j] = r[j - 1];
    r[j] = x; k++;
  }
  return k >= 5 && r[k / 2] < 0.0015;
}

// The frame on screen at the vsync whose window holds `alvo` (a time on the
// release grid): the newest frame released by alvo + half a vsync. Media3
// hands frames over ~40-50 ms before their release; when `alvo` is past the
// newest one by more than a frame (+ half a vsync), the next frame is surely
// up by then: its pts is predicted from the ring's own pts and release steps
// (works at any playback speed), at most 3 frames. 1 = found.
static inline int nv_qtela_no_alvo(const NvQuadroTela *q, double alvo, double periodo, double *pts) {
  double p, r, fps, ritmo = 1.0;
  int k;
  if (!nv_qtela_na_tela(q, alvo + periodo * 0.5, pts)) return 0;
  if (!nv_qtela_ultimo(q, &p, &r) || *pts != p) return 1;   // a newer frame is known: it is later
  fps = nv_qtela_fps(q);
  if (fps <= 0.0) return 1;
  { int a = (q->prox - q->n + 2 * NV_QTELA_N) % NV_QTELA_N;
    double dp = p - q->pts[a], dr = r - q->rel[a];
    if (dp > 0.1 && dr > 0.0) ritmo = dr / dp; }   // release s per video s (1 / speed)
  for (k = 0; k < 3; k++) {
    double prox = r + ritmo / fps;
    /* Its release snaps to a vsync within one vsync of `prox`: surely by
     * alvo's vsync only if prox + 1 vsync <= alvo + half a vsync. */
    if (alvo < prox + periodo * 0.5) break;   // may not be up yet: keep the known one
    r = prox; p += 1.0 / fps;
  }
  *pts = p;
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
