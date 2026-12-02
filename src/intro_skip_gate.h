// When the automatic intro skip may fire.
//
// `tocando` arrives when the host accepted Start, not when the demuxer can seek. Measured (log 23/11): "[player] tocando em 1646 ms", the auto skip 3 ms later, "Failed to set play position : InvalidState", the player died, and the reconnect repeated the same seek three times. Two sources ended in "escolha manual nao abriu em 25001 ms: erro de fonte" and the sheet blamed them ("8 ja recusada(s) pelo automatico") when the defect was the seek.
//
// Two conditions, each with a measured case behind it. The position moved: it is the only proof of a decoded frame this TV exposes, and the same one the subtitle settle window has used since #251. A position that advances requires the demuxer to be running, which is what the seek needs. A recently refused seek holds the next attempt: `video_busca_falhas` only grows, and `refusalAgeMs` is how long ago the last refusal was seen, -1 = never.
//
// The hold is short on purpose, not a number picked by feel. The intros on this show are 49-54 s (one was 264 s) and the skip exists to land in the first seconds of that, so a 30 s hold ate the whole intro and turned the skip into "never skips". Two seconds cover the case in the log, where the seek is refused, the player reopens, and the position moves again about 2 s later. The hold is not what prevents the three repeats either: not resending a seek on top of a refusal is, and 2 s already separates attempts.
#define INTRO_SKIP_MIN_POS_S     0.25
#define INTRO_SKIP_HOLD_MS    2000u
#define INTRO_SKIP_MAX_ATTEMPTS  2

// Tizen 4/5 only (`NV_TPK40`, the Tizen 4/5 package). The measured case is a Tizen 5.0 set whose demuxer refuses a seek until the position has moved. No log from a Tizen 6+ set exists to say whether it has the same race, so the gate stays where the evidence is: on 6+ the skip fires exactly as before. It is `static inline`, so on every other build the call folds to a constant.
#ifdef NV_TPK40
// pos: current position (s); seekInFlight: unconfirmed seek; refusalAgeMs: -1 = never.
static inline int nv_intro_skip_ready(double pos, int seekInFlight, long refusalAgeMs) {
  if (refusalAgeMs >= 0 && (unsigned long)refusalAgeMs < INTRO_SKIP_HOLD_MS) return 0;
  if (seekInFlight) return 0;
  return pos >= INTRO_SKIP_MIN_POS_S;
}
static inline int nv_intro_skip_can_retry(int attempts) {
  return attempts < INTRO_SKIP_MAX_ATTEMPTS;
}
#else
static inline int nv_intro_skip_ready(double pos, int seekInFlight, long refusalAgeMs) {
  (void)pos; (void)seekInFlight; (void)refusalAgeMs;
  return 1;                          // not 4/5: the skip behaves as it always did
}
static inline int nv_intro_skip_can_retry(int attempts) {
  (void)attempts;
  return 0;
}
#endif
