// PAUSED, OR JUST THE SAME VIDEO FRAME AGAIN? (owner 07/12/2026, S21 Kaguya
// pan "frame is early, goes away, comes back").
//
// assrender_desenhar used to call the picture "stopped" after the same
// instant 3 times in a row, and a stopped picture turns render-ahead off: the
// queue (frames made up to 8 frames AHEAD) counts as due and the newest one
// goes up. But the instant is snapped to the video frame, and the screen draws
// faster than the video: 24 fps on a 120 Hz screen repeats each instant ~5
// times while PLAYING. Every video frame the sign jumped 4+ frames ahead and
// came back (log: 4+ = 102, back = 102 per 10 s). At 60 Hz it is 2-3 repeats,
// so it only hit now and then (4+ = 10, back = 9).
//
// Stopped now means: the same instant for longer than 2.5 video frames (at
// least 100 ms) of real time. A playing picture never holds one frame that
// long; a pause still shows the exact frame 0.1 s after it starts.
#ifndef NV_ASSPARADO_H
#define NV_ASSPARADO_H

typedef struct {
  long long ultMs;   // last instant asked
  double    desde;   // monotonic s when it was first asked
  int       visto;
} NvAssParado;

#define NV_ASS_PARADO_MIN_S 0.100

// 1 = the picture is stopped (pause, buffering, a clock with no new sample).
static inline int nv_ass_parado(NvAssParado *p, long long agoraMs, double monoS, double fps) {
  double lim = fps > 0.0 ? 2.5 / fps : NV_ASS_PARADO_MIN_S;
  if (lim < NV_ASS_PARADO_MIN_S) lim = NV_ASS_PARADO_MIN_S;
  if (!p->visto || agoraMs != p->ultMs) {
    p->ultMs = agoraMs; p->desde = monoS; p->visto = 1;
    return 0;
  }
  return monoS - p->desde >= lim;
}

#endif
