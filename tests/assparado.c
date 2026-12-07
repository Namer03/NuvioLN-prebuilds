// Paused or the same video frame again (src/assparado.h).
//   bash tests/assparado.sh
#include <math.h>
#include <stdio.h>
#include "assparado.h"

static int falhas;
#define CONFERE(c, ...) do { if (!(c)) { falhas++; printf("FAILED: " __VA_ARGS__); printf("\n"); } } while (0)

// The instant assrender_desenhar sees: the middle of the video frame.
static long long na_grade(double s, double fps) {
  return llround((floor(s * fps + 0.02) + 0.5) * 1000.0 / fps);
}

// Play `seg` s of `fps` video drawn at `hz` (with a `jank` s frame every
// `cada` draws); count the draws called stopped and what the old rule
// (the same instant 3 times in a row) would have said.
static void tocar(double fps, double hz, double seg, double jank, int cada, int *novo, int *velho) {
  NvAssParado p = {0};
  long long ult = -1; int rep = 0, i = 0;
  double t = 0.0;
  *novo = *velho = 0;
  while (t < seg) {
    long long a = na_grade(t, fps);
    if (a == ult) rep++; else rep = 0;
    ult = a;
    if (rep >= 3) (*velho)++;
    if (nv_ass_parado(&p, a, 100.0 + t, fps)) (*novo)++;
    t += (cada && ++i % cada == 0) ? jank : 1.0 / hz;
  }
}

int main(void) {
  int novo, velho;
  tocar(23.976, 120.0, 10.0, 0, 0, &novo, &velho);
  printf("24 fps at 120 Hz, 10 s: old rule stopped on %d draws, now %d\n", velho, novo);
  CONFERE(velho > 100, "the old rule should have tripped at 120 Hz (%d)", velho);
  CONFERE(novo == 0, "playing at 120 Hz is never stopped (%d)", novo);
  tocar(23.976, 60.0, 10.0, 0.050, 37, &novo, &velho);
  printf("24 fps at 60 Hz with a 50 ms jank now and then: old %d, now %d\n", velho, novo);
  CONFERE(novo == 0, "playing at 60 Hz with janks is never stopped (%d)", novo);
  tocar(23.976, 90.0, 10.0, 0.083, 50, &novo, &velho);
  CONFERE(novo == 0, "playing at 90 Hz with 83 ms janks is never stopped (%d)", novo);
  tocar(60.0, 120.0, 10.0, 0, 0, &novo, &velho);
  CONFERE(novo == 0, "60 fps video at 120 Hz is never stopped (%d)", novo);

  { // A pause: stopped once 100 ms (2.5 frames at 24 fps = 104 ms) went by.
    NvAssParado p = {0};
    double t; int primeiro = -1, k = 0;
    for (t = 0.0; t < 0.5; t += 1.0 / 120.0, k++)
      if (nv_ass_parado(&p, 5000, t, 23.976) && primeiro < 0) primeiro = k;
    printf("pause: stopped from %.0f ms\n", primeiro * 1000.0 / 120.0);
    CONFERE(primeiro >= 0 && primeiro * (1.0 / 120.0) >= 0.100 && primeiro * (1.0 / 120.0) < 0.120,
            "a pause is seen after ~104 ms (%d)", primeiro);
    CONFERE(!nv_ass_parado(&p, 5042, 0.6, 23.976), "a new instant plays again");
  }
  { // No fps known yet: 100 ms.
    NvAssParado p = {0};
    nv_ass_parado(&p, 1, 0.0, 0.0);
    CONFERE(!nv_ass_parado(&p, 1, 0.099, 0.0), "no fps: not yet at 99 ms");
    CONFERE(nv_ass_parado(&p, 1, 0.100, 0.0), "no fps: stopped at 100 ms");
  }
  if (falhas) { printf("assparado: %d FAILED\n", falhas); return 1; }
  printf("assparado: ok\n");
  return 0;
}
