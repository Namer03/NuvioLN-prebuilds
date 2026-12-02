// The intro-skip gate is Tizen 4/5 only (src/intro_skip_gate.h). On every other build the
// rule must answer "yes" no matter what, so the skip behaves exactly as it did
// before the fix: a Tizen 6+ set must not inherit a wait that was measured on a
// Tizen 5.0 pipeline.
//
//   bash tests/intro_skip_gate.sh   (builds this without NV_TPK40)
#include "../src/intro_skip_gate.h"
#include <stdio.h>

int main(void) {
  struct { double pos; int seekInFlight; long refusalAgeMs; const char *label; } cases[] = {
    { 0.0, 1, 0,     "pos 0, seek in flight, just refused" },
    { 0.0, 0, -1,    "pos 0, idle, never refused" },
    { 0.0, 0, 500,   "pos 0, refused 0.5 s ago" },
  };
  int i, failures = 0;
  int n = (int)(sizeof cases / sizeof cases[0]);
  for (i = 0; i < n; i++) {
    int r = nv_intro_skip_ready(cases[i].pos, cases[i].seekInFlight, cases[i].refusalAgeMs);
    printf("  %-42s -> %d %s\n", cases[i].label, r, r == 1 ? "ok" : "FALSE");
    if (r != 1) failures++;
  }
  if (failures) { printf("intro_skip_gate_6plus: %d false (the 4/5 gate leaked)\n", failures); return 1; }
  printf("intro_skip_gate_6plus: ok (not 4/5: the skip behaves as before)\n");
  return 0;
}
