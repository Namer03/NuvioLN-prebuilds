// Ver legimagem.h.
#include "legimagem.h"

#if defined(NV_TPK)
#include "video.h"
#include "assperf.h"
#include "dados.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LI_ARQ "legimagem.txt"
#define LI_PADRAO 171   /* normal scenes; owner 02/12/2026 (S95C, log 8) */
#define LI_MAX 300
#define LI_TIPOS 16
/* Busy scenes (assperf_pesado) have their own value, key + "p". */
#define LI_PESADA_PADRAO 203   /* busy scenes (big blurs); owner 02/12/2026 (S95C, log 12) */

static struct { char chave[12]; int ms; } tipos[LI_TIPOS];
static int nTipos, lido;

static void ler(void) {
  char *t, *l, *nl;
  if (lido) return;
  lido = 1;
  t = dados_ler(LI_ARQ);
  if (!t) return;
  for (l = t; l && *l && nTipos < LI_TIPOS; l = nl) {
    char *eq;
    nl = strchr(l, '\n'); if (nl) *nl++ = 0;
    eq = strchr(l, '=');
    if (!eq || eq == l || eq - l >= (long)sizeof tipos[0].chave) continue;
    *eq = 0;
    snprintf(tipos[nTipos].chave, sizeof tipos[nTipos].chave, "%s", l);
    tipos[nTipos].ms = atoi(eq + 1);
    if (tipos[nTipos].ms < 0) tipos[nTipos].ms = 0;
    if (tipos[nTipos].ms > LI_MAX) tipos[nTipos].ms = LI_MAX;
    nTipos++;
  }
  free(t);
}

static void gravar(void) {
  char b[512]; size_t o = 0;
  int i;
  for (i = 0; i < nTipos && o < sizeof b; i++)
    o += (size_t)snprintf(b + o, sizeof b - o, "%s=%d\n", tipos[i].chave, tipos[i].ms);
  dados_gravar(LI_ARQ, b);
}

/* 23.976 and 24 behave the same; so do 29.97/30 and 59.94/60. */
static int fpsArredondado(double fps) {
  static const int nomes[] = { 24, 25, 30, 48, 50, 60, 120 };
  int i, melhor = 0;
  if (fps <= 1.0) return 0;
  for (i = 1; i < (int)(sizeof nomes / sizeof nomes[0]); i++)
    if (fabs(fps - nomes[i]) < fabs(fps - nomes[melhor])) melhor = i;
  return nomes[melhor];
}

static void chaveAtual(char *k, size_t n) {
  double fps; int hdr, f;
  video_tpk_quadro(&fps, &hdr);
  f = fpsArredondado(fps);
  if (f) snprintf(k, n, "%d%s", f, hdr ? "h" : "");
  else snprintf(k, n, "x%s", hdr ? "h" : "");
}
static void chavePesada(char *k, size_t n) {
  char b[8];   // "120h" at most
  chaveAtual(b, sizeof b);
  snprintf(k, n, "%sp", b);
}

static int achar(const char *k) {
  int i;
  for (i = 0; i < nTipos; i++) if (!strcmp(tipos[i].chave, k)) return i;
  return -1;
}

static int valor_leve(void) {
  char k[12]; int i;
  chaveAtual(k, sizeof k);
  i = achar(k);
  return i >= 0 ? tipos[i].ms : LI_PADRAO;
}
static int valor_pesado(void) {
  char k[12]; int i;
  chavePesada(k, sizeof k);
  i = achar(k);
  return i >= 0 ? tipos[i].ms : LI_PESADA_PADRAO;
}
/* mpv engine too (07/12/2026): esplus shows the picture on the TV's video
 * plane, and mpv only draws an empty placeholder frame for it, so mpv's clock
 * is not the picture on screen. The plane runs behind the graphics layer by
 * the same delay as with the Samsung player. */
/* mpv draws the video itself (mpv video output = mpv draws): the picture is
 * on the graphics layer too, no plane delay. */
int video_mpv_gl(void) __attribute__((weak));
int legimagem_ms(void) {
  ler();
  if (video_mpv_gl && video_mpv_gl()) return 0;
  return assperf_pesado() ? valor_pesado() : valor_leve();
}
/* GLIDE (owner 02/12/2026, Kaguya "judders a little"): the busy flag switches
 * the value by 35 ms (170 -> 205 on the S95C) in one UI frame, so the subtitle
 * clock jumped back a frame (a repeated picture) or forward one (a skipped
 * picture) at the start and end of every busy stretch. The value now moves
 * at most LI_DESLIZA ms per second of playback toward the scene's value (35 ms
 * in ~0.6 s: the clock runs 6 % slow or fast meanwhile, no step). A changed
 * setting (legimagem_ajustar/_restaurar) or a gap in the calls snaps. */
#define LI_DESLIZA 60.0
static double suave = -1.0, suaveT;
static int suavePulo;
static int suaveVirou;   // flips of the busy value since the last read (log)
static int suaveAlvoAnt = -1;
double legimagem_ms_suave(double agora) {
  int alvo = legimagem_ms();
  if (suaveAlvoAnt >= 0 && alvo != suaveAlvoAnt) suaveVirou++;
  suaveAlvoAnt = alvo;
  if (suave < 0.0 || suavePulo || agora - suaveT > 0.5 || agora < suaveT) {
    suave = alvo; suavePulo = 0;
  } else {
    double passo = (agora - suaveT) * LI_DESLIZA;
    if (suave < alvo) suave = suave + passo < alvo ? suave + passo : alvo;
    else if (suave > alvo) suave = suave - passo > alvo ? suave - passo : alvo;
  }
  suaveT = agora;
  return suave;
}
int legimagem_viradas(void) { int n = suaveVirou; suaveVirou = 0; return n; }
void legimagem_valores(int *leve, int *pesada, int *agoraPesada) {
  ler();
  *leve = valor_leve(); *pesada = valor_pesado(); *agoraPesada = assperf_pesado();
}

void legimagem_ajustar(int deltaMs, int pesada) {
  char k[12]; int i;
  ler();
  if (pesada < 0) pesada = assperf_pesado();   // -1: o valor da cena que esta na tela
  if (pesada) chavePesada(k, sizeof k); else chaveAtual(k, sizeof k);
  i = achar(k);
  if (i < 0) {
    int base = pesada ? valor_pesado() : LI_PADRAO;
    if (nTipos >= LI_TIPOS) i = nTipos - 1;
    else i = nTipos++;
    snprintf(tipos[i].chave, sizeof tipos[i].chave, "%s", k);
    tipos[i].ms = base;
  }
  tipos[i].ms += deltaMs;
  if (tipos[i].ms < 0) tipos[i].ms = 0;
  if (tipos[i].ms > LI_MAX) tipos[i].ms = LI_MAX;
  suavePulo = 1;   // a changed value shows at once (no glide)
  gravar();
}

void legimagem_restaurar(void) {
  char k[2][12]; int j, i;
  ler();
  chaveAtual(k[0], sizeof k[0]);
  chavePesada(k[1], sizeof k[1]);
  for (j = 0; j < 2; j++)
    if ((i = achar(k[j])) >= 0) { tipos[i] = tipos[--nTipos]; }
  suavePulo = 1;
  gravar();
}

double legimagem_fps(void) {
  double fps; int hdr;
  return video_tpk_quadro(&fps, &hdr) ? fps : 0.0;
}

#else
int  legimagem_ms(void) { return 0; }
void legimagem_valores(int *leve, int *pesada, int *agoraPesada) { *leve = *pesada = 0; *agoraPesada = 0; }
void legimagem_ajustar(int deltaMs, int pesada) { (void)deltaMs; (void)pesada; }
void legimagem_restaurar(void) {}
double legimagem_ms_suave(double agora) { (void)agora; return 0.0; }
int legimagem_viradas(void) { return 0; }
double legimagem_fps(void) { return 0.0; }
#endif
