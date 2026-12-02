// The automatic intro skip must not fire before the player can seek.
//
// Defect (log 23/11): "[player] tocando em 1646 ms" and 3 ms later the auto skip, "Failed to set play position : InvalidState", the player died, and the reconnect repeated the SAME seek three times. Two sources ended in "escolha manual nao abriu em 25001 ms: erro de fonte", and the app blamed the sources ("8 ja recusada(s) pelo automatico") when the problem was the seek.
//
// The decision has two halves and both matter: a position that moved, which is the only proof of a decoded frame this TV gives (#251), and a refused seek holding the next attempt instead of resending on top of the failure.
//
// The third thing it pins is the TIMING: the skip is only useful if it lands inside the intro, so the wait is checked against the shortest intro measured in the log.
//
//   bash tests/intro_skip_gate.sh
#include "../src/intro_skip_gate.h"
#include "../src/creditosauto.h"
#include <stdio.h>

static int failures;
static void ok(int cond, const char *label) {
  printf("  %-66s %s\n", label, cond ? "ok" : "false");
  if (!cond) failures++;
}

// The rule is the production one (src/intro_skip_gate.h), called and not copied. A copy would pass with the code broken, which happened twice in this session.
#define canSkip(pos, seekInFlight, refusalAgeMs) nv_intro_skip_ready((pos), (seekInFlight), (refusalAgeMs))

int main(void) {
  printf("intro skip: both conditions\n");

  // The case from the log: playing, but the position has not moved yet.
  ok(canSkip(0.0, 0, -1) == 0, "position 0.00 s does not skip (nothing proves the demuxer runs)");
  ok(canSkip(0.10, 0, -1) == 0, "below 0.25 s still does not skip");
  ok(canSkip(0.30, 0, -1) == 1, "position passed 0.25 s: may skip");

  // A seek in flight: do not send another.
  ok(canSkip(5.0, 1, -1) == 0, "a seek in flight does not trigger another skip");

  // A recent refusal: wait, and do not repeat three times like the log.
  ok(canSkip(5.0, 0, 0) == 0, "refused now: does not skip");
  ok(canSkip(5.0, 0, 1000) == 0, "refused 1 s ago: still waits for the next frame");
  ok(canSkip(5.0, 0, 2100) == 1, "refused 2.1 s ago: tries again");

  // What matters most: the skip must land INSIDE the intro. Measured in the log,
  // intros run 49-54 s (one 264 s). If the wait plus the time to the first frame
  // exceeded that, the skip would become "nothing" and the fix would be useless.
  {
    const double shortestIntro = 49.0;
    double worst = 1.646 + INTRO_SKIP_HOLD_MS / 1000.0 + INTRO_SKIP_MIN_POS_S;
    printf("  worst case before it may skip: %.2f s (shortest intro: %.0f s)\n", worst, shortestIntro);
    ok(worst < shortestIntro / 2.0,
       "the skip still lands in the first half of the shortest intro");
  }

  // Retry cap: a refused auto-skip may retry once, then stops so a broken file cannot loop forever.
  ok(nv_intro_skip_can_retry(1) == 1, "first refusal allows one retry");
  ok(nv_intro_skip_can_retry(INTRO_SKIP_MAX_ATTEMPTS) == 0, "reaching max attempts stops retrying");

  // Pending-seek interaction: creditosauto_buscar() arms buscaPendente for 8 s; clearing it on
  // refusal lets the retry fire right after the 2 s hold instead of waiting 8 + 2 = 10 s.
  {
    CreditosAuto ca;
    unsigned t, retryAt = 0;
    int skipPending = 1, skipRefusalSeen = 0, skipAttempts = 1;
    unsigned skipRefusalAt = 0;
    creditosauto_zerar(&ca);
    creditosauto_buscar(&ca, 90.25);
    for (t = 1050; t <= 12000; t += 16) {
      // Refusal observed before `!ca.buscaPendente` runs (mirrors observeSkipRefusal in player.c).
      if (t == 1050 && skipPending) {
        skipRefusalAt = t; skipRefusalSeen = 1; skipPending = 0;
        ca.buscaPendente = 0;
      }
      if (!ca.buscaPendente &&
          nv_intro_skip_ready(1.0, 0, skipRefusalSeen ? (long)(t - skipRefusalAt) : -1) &&
          nv_intro_skip_can_retry(skipAttempts)) {
        retryAt = t;
        break;
      }
      creditosauto_aguardar(&ca, 1.0, 1, 0, t);
    }
    ok(retryAt > 0 && retryAt - 1050u <= INTRO_SKIP_HOLD_MS + 32u,
       "refused seek clears pending guard and retries right after 2 s hold");
  }

  // And the case that must keep working: a resume in the middle, where the position is already past and no seek is in flight.
  ok(canSkip(1200.0, 0, -1) == 1, "a mid-episode resume skips normally");

  if (failures) { printf("intro_skip_gate: %d false\n", failures); return 1; }
  printf("intro_skip_gate: ok\n");
  return 0;
}
