// Screen look-ahead for the subtitles: the EGL part (see telalead.h).
// Main thread only: the subtitle clock is read while drawing, and the swap
// follows on the same thread.
#include "telalead.h"

#ifdef NV_ANDROID
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "quadrotela.h"
#include "video.h"

#ifndef EGL_TIMESTAMPS_ANDROID
#define EGL_TIMESTAMPS_ANDROID            0x3430
#endif
#ifndef EGL_DISPLAY_PRESENT_TIME_ANDROID
#define EGL_DISPLAY_PRESENT_TIME_ANDROID  0x343A
#endif
#ifndef EGL_TIMESTAMP_PENDING_ANDROID
#define EGL_TIMESTAMP_PENDING_ANDROID     ((EGLint)-2)
#endif
typedef long long NvEglNs;    // EGLnsecsANDROID
typedef unsigned long long NvEglId;   // EGLuint64KHR
typedef EGLBoolean (*NvProxId)(EGLDisplay, EGLSurface, NvEglId *);
typedef EGLBoolean (*NvTempos)(EGLDisplay, EGLSurface, NvEglId, EGLint, const EGLint *, NvEglNs *);
typedef EGLBoolean (*NvTemTempo)(EGLDisplay, EGLSurface, EGLint);
typedef EGLBoolean (*NvPoeTempo)(EGLDisplay, EGLSurface, NvEglNs);
typedef EGLBoolean (*NvCompTempos)(EGLDisplay, EGLSurface, EGLint, const EGLint *, NvEglNs *);
typedef EGLBoolean (*NvCompTem)(EGLDisplay, EGLSurface, EGLint);
#ifndef EGL_COMPOSITE_INTERVAL_ANDROID
#define EGL_COMPOSITE_INTERVAL_ANDROID    0x3432
#endif

static NvTelaLead tela;
static double ultLeitura = -1.0;
static EGLSurface superficie = EGL_NO_SURFACE;
static int estado;            // 0 = not tried on this surface, 1 = on, -1 = can't
static NvProxId proxId;
static NvTempos tempos;
static int avisou;

/* PINNED PRESENT (quadrotela.h): per surface, eglPresentationTimeANDROID and
 * the compositor's vsync interval; per frame, the present time chosen while
 * drawing (telalead_alvo) and given to Android right before the swap. */
static NvPoeTempo poeTempo;
static NvCompTempos compTempos;
static int pinEstado;            // 0 = not tried on this surface, 1 = on, -1 = can't
static int pinAvisou;
static double periodo;           // vsync interval from the compositor, s (0 = unknown)
static int pinFeito;             // this frame asked (telalead_alvo)
static double pinAlvo, pinPts;   // this frame's present time (0 = not pinned) and video frame
static double pinUlt = -10.0;    // last pinned swap (mono s)
static double pinExtra;          // added to the lead after late swaps, s
static double tardeUlt = -10.0;  // last late swap (mono s)
static struct { NvEglId id; double alvo; } pinPend[NV_TELA_PEND];
static int pinN;
static unsigned pinQuadros, pinTarde;   // since the last 10 s log line
#define PIN_EXTRA_MAX 0.030

static double mono(void) {
  struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
  return (double)ts.tv_sec + ts.tv_nsec / 1e9;
}

void telalead_leitura(double agora) { ultLeitura = agora; }

// Once per surface (SDL recreates it after a lost surface): is the extension
// there, does the TV report "shown" times, and switch them on.
static int ligar(EGLDisplay d, EGLSurface s) {
  const char *ext = eglQueryString(d, EGL_EXTENSIONS);
  NvTemTempo tem;
  if (!ext || !strstr(ext, "EGL_ANDROID_get_frame_timestamps")) return -1;
  proxId = (NvProxId)eglGetProcAddress("eglGetNextFrameIdANDROID");
  tempos = (NvTempos)eglGetProcAddress("eglGetFrameTimestampsANDROID");
  tem = (NvTemTempo)eglGetProcAddress("eglGetFrameTimestampSupportedANDROID");
  if (!proxId || !tempos || !tem) return -1;
  if (!tem(d, s, EGL_DISPLAY_PRESENT_TIME_ANDROID)) return -1;
  if (!eglSurfaceAttrib(d, s, EGL_TIMESTAMPS_ANDROID, EGL_TRUE)) return -1;
  return 1;
}

// Pinning needs the present-time call and the compositor's vsync interval
// (both in Android 8+ drivers that report frame times; the S21 has them).
static int ligarPin(EGLDisplay d, EGLSurface s) {
  const char *ext = eglQueryString(d, EGL_EXTENSIONS);
  NvCompTem tem;
  if (!ext || !strstr(ext, "EGL_ANDROID_presentation_time") ||
      !strstr(ext, "EGL_ANDROID_get_frame_timestamps")) return -1;
  poeTempo = (NvPoeTempo)eglGetProcAddress("eglPresentationTimeANDROID");
  compTempos = (NvCompTempos)eglGetProcAddress("eglGetCompositorTimingANDROID");
  tem = (NvCompTem)eglGetProcAddress("eglGetCompositorTimingSupportedANDROID");
  if (!poeTempo || !compTempos || !tem || !tem(d, s, EGL_COMPOSITE_INTERVAL_ANDROID)) return -1;
  return 1;
}

int telalead_alvo(double agora, double *alvo, double *pts) {
  if (!pinFeito) {
    pinFeito = 1; pinAlvo = 0.0;
    if (pinEstado > 0 && periodo > 0.0) {
      double a, p;
      if (video_quadro_alvo(agora + nv_pin_lead(periodo) + pinExtra, periodo, &a, &p)) { pinAlvo = a; pinPts = p; }
    }
  }
  if (pinAlvo <= 0.0) return 0;
  *alvo = pinAlvo; *pts = pinPts;
  return 1;
}
// Pinned now or a moment ago: the main loop keeps the vsync-paced swap (no
// flapping between the two pacings on a frame without subtitles).
int telalead_fixado(void) { return (pinFeito && pinAlvo > 0.0) || mono() - pinUlt < 0.5; }
void telalead_fim_quadro(void) { pinFeito = 0; pinAlvo = 0.0; }
void telalead_pin_relatorio(unsigned *quadros, unsigned *tarde, double *leadMs, double *periodoMs, int *estado) {
  *quadros = pinQuadros; *tarde = pinTarde; pinQuadros = pinTarde = 0;
  *leadMs = periodo > 0.0 ? (nv_pin_lead(periodo) + pinExtra) * 1000.0 : 0.0;
  *periodoMs = periodo * 1000.0;
  *estado = pinEstado;
}

// Pinned frames already swapped: shown later than their vsync = the lead is
// too short for this phone (a slow frame missed the deadline). Two within
// 2 s: half a vsync more, up to PIN_EXTRA_MAX.
static void conferirPin(EGLDisplay d, EGLSurface s, double agora) {
  int i;
  for (i = 0; i < pinN; ) {
    static const EGLint qual[1] = { EGL_DISPLAY_PRESENT_TIME_ANDROID };
    NvEglNs v = 0;
    int tira = 1;
    if (tempos(d, s, pinPend[i].id, 1, qual, &v)) {
      if (v == EGL_TIMESTAMP_PENDING_ANDROID) tira = 0;
      else if (v > 0 && v / 1e9 > pinPend[i].alvo + periodo * 1.3) {
        pinTarde++;
        if (agora - tardeUlt < 2.0 && pinExtra < PIN_EXTRA_MAX) {
          pinExtra += periodo * 0.5;
          if (pinExtra > PIN_EXTRA_MAX) pinExtra = PIN_EXTRA_MAX;
          printf("[ass] pinned present: frames late for their vsync; lead now %.0f ms\n",
                 (nv_pin_lead(periodo) + pinExtra) * 1000.0);
          fflush(stdout);
          tardeUlt = -10.0;
        } else tardeUlt = agora;
      }
    }
    if (tira) { pinPend[i] = pinPend[--pinN]; } else i++;
  }
}

void telalead_antes_troca(void) {
  EGLDisplay d = eglGetCurrentDisplay();
  EGLSurface s = eglGetCurrentSurface(EGL_DRAW);
  double agora = mono();
  int i;
  if (d == EGL_NO_DISPLAY || s == EGL_NO_SURFACE) return;
  if (s != superficie) { superficie = s; estado = 0; tela.nPend = 0; pinEstado = 0; pinN = 0; periodo = 0.0; }
  if (!pinEstado) {
    pinEstado = ligarPin(d, s);
    if (!pinAvisou || pinEstado > 0) {
      printf("[ass] pinned present: %s\n", pinEstado > 0
             ? "on (subtitle frames go on screen with their video frame)"
             : "this TV can't pin frames to a vsync; screen look-ahead instead");
      fflush(stdout);
      pinAvisou = 1;
    }
  }
  if (pinEstado > 0) {
    static const EGLint qual[1] = { EGL_COMPOSITE_INTERVAL_ANDROID };
    NvEglNs v = 0;
    if (compTempos(d, s, 1, qual, &v) && v > 3000000 && v < 50000000) periodo = v / 1e9;
    if (pinFeito && pinAlvo > 0.0) {
      poeTempo(d, s, (NvEglNs)(pinAlvo * 1e9 + 0.5));
      pinUlt = agora; pinQuadros++;
    }
  }
  if (!estado) {
    estado = ligar(d, s);
    if (!avisou || estado > 0) {
      printf("[ass] screen look-ahead: %s\n", estado > 0
             ? "this TV reports when each frame is shown; measuring"
             : "this TV does not report when frames are shown; subtitles read the clock at draw time");
      fflush(stdout);
      avisou = 1;
    }
  }
  if (estado < 0) return;
  // Frames already swapped: when were they shown?
  for (i = 0; i < tela.nPend; ) {
    static const EGLint qual[1] = { EGL_DISPLAY_PRESENT_TIME_ANDROID };
    NvEglNs v = 0;
    if (!tempos(d, s, (NvEglId)tela.id[i], 1, qual, &v)) { nv_telalead_tirar(&tela, i); continue; }   // too old
    if (v == EGL_TIMESTAMP_PENDING_ANDROID) { i++; continue; }
    if (v <= 0) { nv_telalead_tirar(&tela, i); continue; }   // never shown (dropped frame)
    nv_telalead_mostrado(&tela, i, v / 1e9);
  }
  if (pinEstado > 0) conferirPin(d, s, agora);
  // This frame: its id, and when it read the subtitle clock (this frame only).
  { NvEglId id;
    double lido = ultLeitura >= 0.0 && agora - ultLeitura < 0.1 ? ultLeitura : agora;
    if (proxId(d, s, &id)) {
      nv_telalead_pendente(&tela, (uint64_t)id, lido);
      if (pinEstado > 0 && pinFeito && pinAlvo > 0.0) {
        if (pinN == NV_TELA_PEND) { int j; for (j = 1; j < pinN; j++) pinPend[j - 1] = pinPend[j]; pinN--; }
        pinPend[pinN].id = id; pinPend[pinN].alvo = pinAlvo; pinN++;
      }
    } }
  ultLeitura = -1.0;
}

// SDL recreates the surface after the app was hidden, and EGL may hand back
// the same handle: check the new one again at the next swap.
void telalead_esquecer(void) { superficie = EGL_NO_SURFACE; }

double telalead_s(void) { return estado > 0 ? nv_telalead_valor(&tela) : 0.0; }
int telalead_estado(int *amostras) { if (amostras) *amostras = tela.n; return estado; }

#else
int    telalead_alvo(double agora, double *alvo, double *pts) { (void)agora; (void)alvo; (void)pts; return 0; }
int    telalead_fixado(void) { return 0; }
void   telalead_fim_quadro(void) {}
void   telalead_pin_relatorio(unsigned *quadros, unsigned *tarde, double *leadMs, double *periodoMs, int *estado) {
  *quadros = *tarde = 0; *leadMs = *periodoMs = 0.0; *estado = -1;
}
void   telalead_leitura(double agora) { (void)agora; }
void   telalead_antes_troca(void) {}
void   telalead_esquecer(void) {}
double telalead_s(void) { return 0.0; }
int    telalead_estado(int *amostras) { if (amostras) *amostras = 0; return -1; }
#endif
