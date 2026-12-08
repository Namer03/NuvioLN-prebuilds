// MPV ENGINE for the Samsung .tpk (claude/mpv-tizen-PLAN.md, test, 2026-12-05).
//
// libmpv (KhooLy's tizen-esplus fork, github.com/Namer03/mpv branch
// nuvio/tizen-esplus) as a SECOND player engine next to the TV's own player
// (tizen-tpk/Video.cs). video_tpk.c talks to "the player" through host
// function pointers (hAbrir, hParar, ...); with Settings > Player engine = mpv
// (test), libmpv.so in the package and the own window up, those pointers are
// this file's functions for the session, so resume, position, menus and track
// choice stay the app's own code. The events go back through the same
// nv_tpk_video_* entry points the .NET host calls.
//
// mpv decodes video on esplusplayer's hardware plane (vd_esplus) under the own
// window (wid), plays audio through the same esplusplayer (ao_esplus, stereo
// PCM), and draws its OSD/subtitles with GL: render API into our own FBO on the
// app thread, drawn over the video hole by player.c (video_mpv_desenhar).
//
// libmpv.so is opened with dlopen from lib/ next to libnuvio.so (like the P2P
// engine): no NEEDED. Everything is under NV_MPV (tools/tpk.sh sets it only
// with NUVIO_MPV_TPK); without it the stubs at the end say "no mpv".
#ifdef NV_TPK
#include <stdio.h>

#ifndef NV_MPV
int  video_mpv_disponivel(void) { return 0; }
int  video_mpv_ativo(void) { return 0; }
int  video_mpv_legenda_quer(void) { return 0; }
int  video_mpv_escolher(int pode) { (void)pode; return 0; }
void video_mpv_desenhar(void) {}
void video_mpv_vigiar(void) {}
int video_mpv_soft_tocando(void) { return 0; }
void video_mpv_host(void *abrir, void *parar, void *pausar, void *buscar, void *volume, void *janela, void *pos, void *escolher, void *aspecto)
{ (void)abrir; (void)parar; (void)pausar; (void)buscar; (void)volume; (void)janela; (void)pos; (void)escolher; (void)aspecto; }
void video_mpv_resumo(char *b, size_t n) { if (b && n) snprintf(b, n, "mpv=none"); }
void video_mpv_migalha(const char *onde) { (void)onde; }
void video_mpv_legenda_recarregar(void) {}
void video_mpv_legenda_escala(void) {}
#else
#include <mpv/client.h>
#include <mpv/render.h>
#include <mpv/render_gl.h>
#include <dirent.h>
#include <dlfcn.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>
#include <sys/syscall.h>
#include <GLES2/gl2.h>
#include "ajustes.h"
#include "assperf.h"
#include "audioescolha.h"   // the audio order, run before mpv picks (on_preloaded)
#include "legimagem.h"   // Picture sync: the video plane's delay behind the graphics layer
#include "mkvfix.h"      // mkvfix_mpv_tap: subtitle blocks from mpv's own download
#include "tpk_egl.h"

void nv_tpk40_etapa(const char *linha);
void nv_tpk_video_evento(int tipo, int a, int b);
void nv_tpk_video_faixa(int tipo, int idx, const char *lingua);
void nv_tpk_video_faixas_fim(int selAudio, int selLeg);
void nv_tpk_video_posicao(int ms, int motivo, int consultaMs, long long carimboNs);
int  tpk_janela_propria(void);
void *tpk_janela_ptr(void);
void tpk_janela_tamanho(int *w, int *h);
int  tpk_principal_rodar(void (*fn)(void *), void *arg, int timeoutMs);
int  tpk_gles_versao(void);
void tpk_vida_evento(const char *fmt, ...);   // tpk_vida.c: unbuffered, survives a crash
void queda_vigiar(void);                      // queda.c: our SIGSEGV handler back on top
void queda_vigia_rapida(void);                // queda.c: ...every 2 ms, from its own thread
// Breadcrumbs for the first mpv frames (S95C: SIGSEGV right after the first
// render): the last one in data/tpk-vida.txt names the step that crashed.
static int migalhas = 4;
#define MIGALHA(...) do { if (migalhas > 0) tpk_vida_evento(__VA_ARGS__); } while (0)
// tpk.c, around the straighten pass and the swap of a frame that had an mpv draw.
void video_mpv_migalha(const char *onde) { if (migalhas > 0 && migalhas < 4) MIGALHA("crumb frame: %s", onde); }
void gfx_estado_externo(void);

// The window mpv's esplus binds the video plane to (Ecore_Wl2_Window*). Own
// window host: that window. NUI host (NuvioTpk60 / NuvioTpk since 2026-12-07):
// Program.cs passes the window the Samsung player binds to (the GLWindow's on
// API8/9 when found, else the main window) with nv_tpk_mpv_janela. mpv draws in
// the app's turn with NUI's GL context current (tpk.c), as the app does.
static void *volatile nuiJanela;
static volatile int nuiW = 1920, nuiH = 1080;
__attribute__((visibility("default")))
void nv_tpk_mpv_janela(void *win, int w, int h) {
  if (w > 0 && h > 0) { nuiW = w; nuiH = h; }
  nuiJanela = win;
  printf("[mpv] video window from the NUI host: %p %dx%d\n", win, nuiW, nuiH);
  fflush(stdout);
}
static void *mpvJanela(void) { return tpk_janela_propria() ? tpk_janela_ptr() : nuiJanela; }
static void mpvTamanho(int *w, int *h) {
  if (tpk_janela_propria()) { tpk_janela_tamanho(w, h); return; }
  *w = nuiW; *h = nuiH;
}
static const char *mpvJanelaNome(void) { return tpk_janela_propria() ? "own" : nuiJanela ? "NUI" : "none"; }

enum { EV_PRONTO = 1, EV_TOCANDO = 2, EV_PAUSADO = 3, EV_FIM = 4, EV_ERRO = 5,
       EV_TAMANHO = 6, EV_BUFFER = 7, EV_VELOCIDADE = 8, EV_BUSCOU = 11,
       EV_RETOMADA = 13, EV_INICIO = 14 };

static void etapa(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
#include <stdarg.h>
static void etapa(const char *fmt, ...) {
  char b[600];
  va_list ap;
  va_start(ap, fmt); vsnprintf(b, sizeof b, fmt, ap); va_end(ap);
  nv_tpk40_etapa(b);
}
static unsigned long fio(void) { return (unsigned long)syscall(SYS_gettid); }
static long long agoraNs(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (long long)t.tv_sec * 1000000000LL + t.tv_nsec;
}

// ---------------------------------------------------------------- libmpv
static struct {
  unsigned long (*client_api_version)(void);
  mpv_handle *(*create)(void);
  int (*initialize)(mpv_handle *);
  void (*terminate_destroy)(mpv_handle *);
  int (*set_option)(mpv_handle *, const char *, mpv_format, void *);
  int (*set_option_string)(mpv_handle *, const char *, const char *);
  int (*set_property)(mpv_handle *, const char *, mpv_format, void *);
  int (*set_property_string)(mpv_handle *, const char *, const char *);
  int (*get_property)(mpv_handle *, const char *, mpv_format, void *);
  char *(*get_property_string)(mpv_handle *, const char *);
  int (*command)(mpv_handle *, const char **);
  int (*command_async)(mpv_handle *, uint64_t, const char **);
  int (*observe_property)(mpv_handle *, uint64_t, const char *, mpv_format);
  mpv_event *(*wait_event)(mpv_handle *, double);
  void (*wakeup)(mpv_handle *);
  int (*request_log_messages)(mpv_handle *, const char *);
  const char *(*error_string)(int);
  const char *(*event_name)(mpv_event_id);
  void (*free)(void *);
  void (*free_node_contents)(mpv_node *);
  int (*render_context_create)(mpv_render_context **, mpv_handle *, mpv_render_param *);
  void (*render_context_set_update_callback)(mpv_render_context *, mpv_render_update_fn, void *);
  uint64_t (*render_context_update)(mpv_render_context *);
  int (*render_context_render)(mpv_render_context *, mpv_render_param *);
  void (*render_context_free)(mpv_render_context *);
  int (*hook_add)(mpv_handle *, uint64_t, const char *, int);
  int (*hook_continue)(mpv_handle *, uint64_t);
} M;
static int carregado;   // 0 not tried, 1 ok, -1 failed
static char erroCarga[300];

// <pkg>/lib/libmpv.so from NUVIO_TPK_ARTE (<pkg>/res/art), which holds even
// when libnuvio.so is the auto-updated copy in data/. (No dladdr here: the
// -include tpk.h pulls the system headers before a _GNU_SOURCE could act.)
static int caminhoMpv(char *c, size_t n) {
  const char *arte = getenv("NUVIO_TPK_ARTE");
  if (!arte) return 0;
  snprintf(c, n, "%s/../../lib/libmpv.so", arte);
  return 1;
}
static int carregar(void) {
  char caminho[600] = "";
  void *h = NULL;
  if (carregado) return carregado > 0;
  carregado = -1;
  if (caminhoMpv(caminho, sizeof caminho)) {
    h = dlopen(caminho, RTLD_NOW | RTLD_LOCAL);
    if (!h) snprintf(erroCarga, sizeof erroCarga, "%s: %s", caminho, dlerror());
  } else snprintf(erroCarga, sizeof erroCarga, "NUVIO_TPK_ARTE not set");
  if (!h) { printf("[mpv] libmpv.so not loaded: %s\n", erroCarga); fflush(stdout); return 0; }
#define S(c, n) *(void **)&M.c = dlsym(h, n)
  S(client_api_version, "mpv_client_api_version"); S(create, "mpv_create"); S(initialize, "mpv_initialize");
  S(terminate_destroy, "mpv_terminate_destroy"); S(set_option, "mpv_set_option");
  S(set_option_string, "mpv_set_option_string"); S(set_property, "mpv_set_property");
  S(set_property_string, "mpv_set_property_string"); S(get_property, "mpv_get_property");
  S(get_property_string, "mpv_get_property_string"); S(command, "mpv_command");
  S(command_async, "mpv_command_async"); S(observe_property, "mpv_observe_property");
  S(wait_event, "mpv_wait_event"); S(wakeup, "mpv_wakeup"); S(request_log_messages, "mpv_request_log_messages");
  S(error_string, "mpv_error_string"); S(event_name, "mpv_event_name"); S(free, "mpv_free");
  S(free_node_contents, "mpv_free_node_contents");
  S(render_context_create, "mpv_render_context_create");
  S(render_context_set_update_callback, "mpv_render_context_set_update_callback");
  S(render_context_update, "mpv_render_context_update");
  S(render_context_render, "mpv_render_context_render");
  S(render_context_free, "mpv_render_context_free");
  S(hook_add, "mpv_hook_add"); S(hook_continue, "mpv_hook_continue");
#undef S
  if (!M.create || !M.initialize || !M.set_option_string || !M.command || !M.wait_event || !M.get_property ||
      !M.render_context_create || !M.render_context_render || !M.observe_property || !M.set_property_string) {
    printf("[mpv] libmpv.so is missing client API symbols\n"); fflush(stdout); return 0;
  }
  printf("[mpv] libmpv.so loaded from %s (client API %lu.%lu)\n", caminho,
         M.client_api_version ? M.client_api_version() >> 16 : 0, M.client_api_version ? M.client_api_version() & 0xffff : 0);
  fflush(stdout);
  carregado = 1;
  return 1;
}

// Settings rows show only when libmpv.so is in the package (ajustes.c).
int video_mpv_disponivel(void) {
  static int sabido = -1;
  if (sabido < 0) {
    char c[600];
    FILE *f = caminhoMpv(c, sizeof c) ? fopen(c, "rb") : NULL;
    sabido = f != NULL;
    if (f) fclose(f);
    printf("[mpv] libmpv.so in this package: %s\n", sabido ? "yes" : "no"); fflush(stdout);
  }
  return sabido;
}

// ---------------------------------------------------------------- state
typedef void (*FnAbrir)(const char *, const char *);
typedef void (*FnSemArg)(void);
typedef void (*FnInt)(int);
typedef void (*FnRet)(int, int, int, int);
typedef int  (*FnPos)(void);
typedef void (*FnEscolher)(int, int);
typedef void (*FnAspecto)(int, int, int, int, int, int, int, int);

static mpv_handle *mpv;
static mpv_render_context *rc;
static pthread_t fioEventos;
static atomic_int ativoSessao;     // this session plays on mpv
static atomic_int posMs, durMsA, tocandoA, pausadoA, temLegenda, sidAtual;
static atomic_int geracao;         // one per open
static atomic_int quadroNovo;
static int resPend, resMs, resPausado, iniPend, iniMs, ehResume;
static double iniPct;   // X-Nuvio-StartPct: the saved point as a percent (the length not known yet)
static int buscaAlvoMs = -1;
static int telaW = 1920, telaH = 1080;
static unsigned abriuEmMs;
static int fiosDespejados;   // the thread dump of a stalled open, once per open
static int prontoEnviado, tocandoEnviado;
static char urlLog[160];
/* The TV refused this file's video (S95C 07/12/2026, H.264 Hi10P: "prepare
 * failed", the picture frozen at 0.9 s). mpv's log line "the TV refused this
 * video" sets recusaPend; the event thread then reopens the file ONCE at the
 * same point with mpv decoding the video itself (videoSoft ->
 * MPV_ESPLUS_VIDEO=soft). That reopen's FILE_LOADED is not a new video for
 * the app (recarregandoSoft): no new track list, no new events. */
static atomic_int videoSoft, recusaPend, recarregandoSoft;
/* "the TV refused this audio" (Surround: more channels or bits than the TV
 * prepares with): mpv has already stepped its PCM ladder down; the same
 * file again at the same point, up to 3 times per open (8 -> 6 -> 6/16-bit
 * -> stereo). */
static atomic_int audioRecusaPend, audioRecargas;
/* "the TV did not take the new audio track" (S95C 2026-12-08: a track picked
 * while the TV was getting ready lost the sound, then the TV never got
 * ready): the same file again at the same point with that track (aidForcado,
 * kept over the picker in antesDeEscolher); counts with audioRecargas. */
static atomic_int faixaPend, aidForcado;
static char urlAberta[8192];

int video_mpv_ativo(void) { return atomic_load(&ativoSessao); }
// One-line state for the lifecycle beat (tpk_vida.c), any thread.
void video_mpv_resumo(char *b, size_t n) {
  if (!b || !n) return;
  snprintf(b, n, "mpv=%s session=%d playing=%d paused=%d pos=%ds dur=%ds",
           mpv ? "up" : "down", atomic_load(&ativoSessao), atomic_load(&tocandoA),
           atomic_load(&pausadoA), atomic_load(&posMs) / 1000, atomic_load(&durMsA) / 1000);
}
int video_mpv_legenda_quer(void) { return atomic_load(&ativoSessao) && atomic_load(&temLegenda); }

// Decided by video_tpk.c at every session open: 1 = this session uses mpv.
int video_mpv_escolher(int pode) {
  int quer = pode && ajustes_mpv_motor() && video_mpv_disponivel() && mpvJanela();
  static int ultimo = -1;
  if (quer && !carregar()) quer = 0;
  if (quer != ultimo) {
    printf("[mpv] engine for this video: %s (setting %s, libmpv %s, video window %s %p, allowed %d)\n",
           quer ? "mpv" : "Samsung", ajustes_mpv_motor() ? "mpv" : "Samsung",
           video_mpv_disponivel() ? (carregado > 0 ? "loaded" : carregado < 0 ? "FAILED" : "present") : "absent",
           mpvJanelaNome(), mpvJanela(), pode);
    fflush(stdout);
    ultimo = quer;
  }
  atomic_store(&ativoSessao, quer);
  return quer;
}

static void logMpv(const char *s) { printf("[mpv] %s\n", s); fflush(stdout); }
static int opcao(const char *k, const char *v) {
  int r = M.set_option_string(mpv, k, v);
  if (r < 0) printf("[mpv] option %s=%s refused: %s\n", k, v, M.error_string ? M.error_string(r) : "?");
  return r;
}
static int prop(const char *k, const char *v) {
  int r = M.set_property_string(mpv, k, v);
  if (r < 0) printf("[mpv] property %s=%s refused: %s\n", k, v, M.error_string ? M.error_string(r) : "?");
  return r;
}
// sub-delay = Delay (Style) + Picture sync (normal scenes, legimagem.c). esplus
// shows the picture on the TV's video plane, behind the graphics layer mpv's
// subtitles are drawn on; mpv's own clock follows its placeholder frame, not
// that picture (S95C 07/12/2026: "not synced at all" without it). Any thread.
static atomic_int atrasoUlt;   // the last Delay the app sent (ms)
/* mpv draws the video (mpv video output = mpv draws, SDR): picture and
 * subtitles leave in the same GL frame, so no Picture sync. Set from
 * video-params/pixelformat (esplus-gl) at every video reconfig. */
static atomic_int mpvDesenha;
int video_mpv_gl(void) { return atomic_load(&ativoSessao) && atomic_load(&mpvDesenha); }
/* mpv decodes the video itself (Hi10P, a video the TV refused): set at the
 * video reconfig, cleared at each open. The thumbnail maker waits while this
 * plays (miniatura.c). */
static atomic_int mpvSoft;
int video_mpv_soft_tocando(void) {
  return atomic_load(&ativoSessao) && atomic_load(&mpvSoft) && !atomic_load(&pausadoA);
}
static void subAtraso(void) {
  char s[32];
  int leve = 0, pesada = 0, ag = 0, a = atomic_load(&atrasoUlt);
  if (!mpv) return;
  legimagem_valores(&leve, &pesada, &ag);
  if (atomic_load(&mpvDesenha)) leve = 0;
  snprintf(s, sizeof s, "%.3f", (a + leve) / 1000.0);
  prop("sub-delay", s);
  printf("[mpv] sub-delay %s s (Delay %d ms + Picture sync %d ms%s)\n", s, a, leve,
         atomic_load(&mpvDesenha) ? ", none: mpv draws the video" : "");
}
static void cmd(const char *a, const char *b, const char *c, const char *d) {
  const char *args[] = { a, b, c, d, NULL };
  int r = M.command(mpv, args);
  if (r < 0) { printf("[mpv] command %s %s refused: %s\n", a, b ? b : "", M.error_string ? M.error_string(r) : "?"); fflush(stdout); }
}

// ---------------------------------------------------------------- memory
static void memoriaLinha(void) {
  char l[256], vmrss[64] = "?", lim[64] = "?", uso[64] = "?";
  FILE *f = fopen("/proc/self/status", "r");
  if (f) { while (fgets(l, sizeof l, f)) if (!strncmp(l, "VmRSS:", 6)) { sscanf(l + 6, "%63s", vmrss); break; } fclose(f); }
  f = fopen("/sys/fs/cgroup/memory/memory.limit_in_bytes", "r");
  if (f) { if (fgets(l, sizeof l, f)) sscanf(l, "%63s", lim); fclose(f); }
  f = fopen("/sys/fs/cgroup/memory/memory.usage_in_bytes", "r");
  if (f) { if (fgets(l, sizeof l, f)) sscanf(l, "%63s", uso); fclose(f); }
  { int64_t cache = -1; double secs = -1;
    if (mpv) { M.get_property(mpv, "demuxer-cache-state/fw-bytes", MPV_FORMAT_INT64, &cache);
               M.get_property(mpv, "demuxer-cache-duration", MPV_FORMAT_DOUBLE, &secs); }
    printf("[mpv] mem VmRSS=%s kB cgroup usage=%s limit=%s demuxer-cache=%lld B %.1f s pos=%d ms\n",
           vmrss, uso, lim, (long long)cache, secs, atomic_load(&posMs)); }
  fflush(stdout);
}

// ---------------------------------------------------------------- threads, load
// One thread of this process: name, state, CPU ticks, where it waits.
typedef struct { int tid; unsigned long ticks; char nome[20]; } FioCpu;
static int lerFio(int tid, FioCpu *f, char *estado, char *wchan, size_t nw, char *sysc, size_t ns) {
  char cam[64], l[512];
  FILE *a;
  f->tid = tid; f->ticks = 0; f->nome[0] = 0;
  if (estado) *estado = '?';
  snprintf(cam, sizeof cam, "/proc/self/task/%d/stat", tid);
  if (!(a = fopen(cam, "r"))) return 0;
  if (fgets(l, sizeof l, a)) {
    char *ab = strchr(l, '('), *fe = strrchr(l, ')');
    if (ab && fe && fe > ab) {
      unsigned long ut = 0, st = 0;
      char est = '?';
      snprintf(f->nome, sizeof f->nome, "%.*s", (int)(fe - ab - 1), ab + 1);
      // after ")": state, then fields 4..13, then utime (14) and stime (15)
      if (sscanf(fe + 2, "%c %*d %*d %*d %*d %*d %*u %*u %*u %*u %*u %lu %lu", &est, &ut, &st) == 3) {
        f->ticks = ut + st;
        if (estado) *estado = est;
      }
    }
  }
  fclose(a);
  if (wchan && nw) {
    wchan[0] = 0;
    snprintf(cam, sizeof cam, "/proc/self/task/%d/wchan", tid);
    if ((a = fopen(cam, "r"))) { if (!fgets(wchan, (int)nw, a)) wchan[0] = 0; fclose(a); }
  }
  if (sysc && ns) {
    sysc[0] = 0;
    snprintf(cam, sizeof cam, "/proc/self/task/%d/syscall", tid);
    if ((a = fopen(cam, "r"))) {
      if (fgets(sysc, (int)ns, a)) { char *e = strpbrk(sysc, " \n"); if (e) *e = 0; } else sysc[0] = 0;
      fclose(a);
    }
  }
  return 1;
}

// Nothing played 10 s after the open (the Hi10P stall: mpv silent after
// "Requesting N threads for decoding"): every thread and where it waits.
static void fiosDespejar(const char *porque) {
  DIR *d = opendir("/proc/self/task");
  struct dirent *de;
  int n = 0;
  printf("[mpv] threads (%s):\n", porque);
  if (!d) { printf("[mpv] threads: /proc/self/task unreadable\n"); fflush(stdout); return; }
  while ((de = readdir(d))) {
    FioCpu f;
    char est, wc[64], sc[24];
    int tid = atoi(de->d_name);
    if (tid <= 0 || !lerFio(tid, &f, &est, wc, sizeof wc, sc, sizeof sc)) continue;
    printf("[mpv]   thread %d %-16s state %c cpu %lu ticks wchan %s syscall %s\n", tid, f.nome, est, f.ticks,
           wc[0] ? wc : "-", sc[0] ? sc : "-");
    n++;
  }
  closedir(d);
  printf("[mpv] threads: %d\n", n);
  fflush(stdout);
}

// Every 5 s while playing: mpv's download speed and read-ahead, the CPU per
// core and the busiest threads (which side runs out when it buffers).
enum { CARGA_FIOS = 160 };
static FioCpu cargaAnt[CARGA_FIOS];
static int cargaAntN;
static unsigned long long cpuAnt[9][2];   // [all, cpu0..7][busy, total]
static long long cargaT;
static void cargaLinha(void) {
  char l[256], nucleos[96] = "";
  unsigned long long agora[9][2] = {{0}};
  int ncpu = 0, pctTotal = -1, o = 0;
  long long t = agoraNs();
  double dt = cargaT ? (t - cargaT) / 1e9 : 0;
  long hz = sysconf(_SC_CLK_TCK);
  FILE *a = fopen("/proc/stat", "r");
  if (a) {
    while (fgets(l, sizeof l, a) && !strncmp(l, "cpu", 3)) {
      unsigned long long v[8] = {0}, tot = 0, ocioso;
      int idx = l[3] == ' ' ? 0 : atoi(l + 3) + 1;
      if (idx > 8) continue;
      sscanf(strchr(l, ' '), "%llu %llu %llu %llu %llu %llu %llu %llu",
             &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7]);
      for (int k = 0; k < 8; k++) tot += v[k];
      ocioso = v[3] + v[4];
      agora[idx][0] = tot - ocioso; agora[idx][1] = tot;
      if (idx > 0 && idx > ncpu) ncpu = idx;
    }
    fclose(a);
  }
  if (cargaT) {
    for (int c = 0; c <= ncpu; c++) {
      unsigned long long db = agora[c][0] - cpuAnt[c][0], dtot = agora[c][1] - cpuAnt[c][1];
      int pct = dtot ? (int)(db * 100 / dtot) : 0;
      if (c == 0) pctTotal = pct;
      else o += snprintf(nucleos + o, sizeof nucleos - o, "%s%d", c > 1 ? "/" : "", pct);
    }
  }
  memcpy(cpuAnt, agora, sizeof cpuAnt);

  // This process's threads: ticks since the last line.
  FioCpu novo[CARGA_FIOS];
  int nn = 0;
  struct { int pct; char nome[20]; } top[4] = {{0}};
  unsigned long somaProc = 0;
  DIR *d = opendir("/proc/self/task");
  struct dirent *de;
  while (d && (de = readdir(d)) && nn < CARGA_FIOS) {
    int tid = atoi(de->d_name);
    if (tid <= 0 || !lerFio(tid, &novo[nn], NULL, NULL, 0, NULL, 0)) continue;
    for (int k = 0; k < cargaAntN; k++) {
      if (cargaAnt[k].tid != tid) continue;
      unsigned long dtk = novo[nn].ticks - cargaAnt[k].ticks;
      int pct = dt > 0 && hz > 0 ? (int)(dtk * 100.0 / (dt * hz)) : 0;
      somaProc += dtk;
      for (int q = 0; q < 4; q++) {
        if (pct > top[q].pct) {
          memmove(&top[q + 1], &top[q], (size_t)(3 - q) * sizeof top[0]);
          top[q].pct = pct;
          snprintf(top[q].nome, sizeof top[q].nome, "%s", novo[nn].nome);
          break;
        }
      }
      break;
    }
    nn++;
  }
  if (d) closedir(d);
  memcpy(cargaAnt, novo, (size_t)nn * sizeof novo[0]);
  cargaAntN = nn;
  cargaT = t;
  if (dt <= 0) return;   // the first call only takes the baseline

  int64_t vel = -1; double adiante = -1;
  M.get_property(mpv, "cache-speed", MPV_FORMAT_INT64, &vel);
  M.get_property(mpv, "demuxer-cache-duration", MPV_FORMAT_DOUBLE, &adiante);
  printf("[mpv] load: download %.1f Mbit/s, %.1f s read ahead | CPU %d%% (cores %s) | Nuvio %.0f%% of one core; busiest:",
         vel >= 0 ? vel * 8 / 1e6 : -1.0, adiante, pctTotal, nucleos[0] ? nucleos : "?",
         hz > 0 ? somaProc * 100.0 / (dt * hz) : -1.0);
  for (int q = 0; q < 4 && top[q].pct > 0; q++) printf(" %s %d%%", top[q].nome, top[q].pct);
  { // Smoothness: pictures mpv dropped (late on screen / skipped in the
    // decoder) since the open, and the frame rate it estimates it shows.
    int64_t voDrop = -1, decDrop = -1, atrasos = -1;
    double fps = -1;
    M.get_property(mpv, "frame-drop-count", MPV_FORMAT_INT64, &voDrop);
    M.get_property(mpv, "decoder-frame-drop-count", MPV_FORMAT_INT64, &decDrop);
    M.get_property(mpv, "vo-delayed-frame-count", MPV_FORMAT_INT64, &atrasos);
    M.get_property(mpv, "estimated-vf-fps", MPV_FORMAT_DOUBLE, &fps);
    printf(" | frames: %.2f fps, dropped %lld on screen + %lld in the decoder, %lld late",
           fps, (long long)voDrop, (long long)decDrop, (long long)atrasos);
  }
  printf("\n");
  fflush(stdout);
}

// ---------------------------------------------------------------- tracks
static void listarFaixas(void) {
  mpv_node n;
  int selA = -1, selS = -1, nA = 0, nS = 0, temVid = 0;
  if (M.get_property(mpv, "track-list", MPV_FORMAT_NODE, &n) < 0) { logMpv("track-list unavailable"); nv_tpk_video_faixas_fim(-1, -1); return; }
  if (n.format == MPV_FORMAT_NODE_ARRAY) {
    for (int i = 0; i < n.u.list->num; i++) {
      mpv_node *t = &n.u.list->values[i];
      const char *tipo = "", *lang = "", *codec = "", *title = "";
      int64_t id = 0, ch = 0; int sel = 0, ext = 0;
      if (t->format != MPV_FORMAT_NODE_MAP) continue;
      for (int k = 0; k < t->u.list->num; k++) {
        const char *key = t->u.list->keys[k];
        mpv_node *v = &t->u.list->values[k];
        if (!strcmp(key, "type") && v->format == MPV_FORMAT_STRING) tipo = v->u.string;
        else if (!strcmp(key, "lang") && v->format == MPV_FORMAT_STRING) lang = v->u.string;
        else if (!strcmp(key, "codec") && v->format == MPV_FORMAT_STRING) codec = v->u.string;
        else if (!strcmp(key, "title") && v->format == MPV_FORMAT_STRING) title = v->u.string;
        else if (!strcmp(key, "id") && v->format == MPV_FORMAT_INT64) id = v->u.int64;
        else if (!strcmp(key, "demux-channel-count") && v->format == MPV_FORMAT_INT64) ch = v->u.int64;
        else if (!strcmp(key, "selected") && v->format == MPV_FORMAT_FLAG) sel = v->u.flag;
        else if (!strcmp(key, "external") && v->format == MPV_FORMAT_FLAG) ext = v->u.flag;
      }
      printf("[mpv] track %s id=%lld lang=%s codec=%s ch=%lld sel=%d ext=%d title=%.40s\n",
             tipo, (long long)id, lang[0] ? lang : "-", codec, (long long)ch, sel, ext, title);
      if (!strcmp(tipo, "video")) temVid = 1;
      else if (!strcmp(tipo, "audio")) { if (sel) selA = nA; nv_tpk_video_faixa(0, (int)id - 1, lang); nA++; }
      else if (!strcmp(tipo, "sub") && !ext) { if (sel) selS = nS; nv_tpk_video_faixa(1, (int)id - 1, lang); nS++; }
    }
  }
  M.free_node_contents(&n);
  printf("[mpv] tracks: video %d, audio %d (selected %d), subtitles %d (selected %d)\n", temVid, nA, selA, nS, selS);
  fflush(stdout);
  nv_tpk_video_faixas_fim(selA, selS);
}

/* mpv's on_preloaded hook: the file's tracks are known and none is picked
 * yet. The app's audio order (audioescolha.h: the remembered choice, then the
 * preferred languages) picks the audio track NOW, so playback starts on it.
 * It used to be switched after the start (S95C 07/12/2026: Japanese FLAC to
 * English AAC half a second in, a 1.7 s stall). video_tpk.c runs the same
 * order on the list later and finds it already chosen ("fica").
 * The file's text subtitle tracks go to the subtitle tap here too, before mpv
 * reads ahead. */
static void antesDeEscolher(void) {
  enum { MAXA = 32 };
  mpv_node n;
  AudioCand c[MAXA];
  char rot[MAXA][128];
  int64_t ids[MAXA];
  uint64_t textos[MKVFIX_OCULTAS];
  int nA = 0, nT = 0, o = 0, k = -1;
  if (M.get_property(mpv, "track-list", MPV_FORMAT_NODE, &n) < 0) { logMpv("on_preloaded: no track list"); return; }
  if (n.format == MPV_FORMAT_NODE_ARRAY) {
    for (int i = 0; i < n.u.list->num; i++) {
      mpv_node *t = &n.u.list->values[i];
      const char *tipo = "", *lang = "", *codec = "", *title = "";
      int64_t id = 0, src = 0, ch = 0; int ext = 0;
      if (t->format != MPV_FORMAT_NODE_MAP) continue;
      for (int q = 0; q < t->u.list->num; q++) {
        const char *key = t->u.list->keys[q];
        mpv_node *v = &t->u.list->values[q];
        if (!strcmp(key, "type") && v->format == MPV_FORMAT_STRING) tipo = v->u.string;
        else if (!strcmp(key, "lang") && v->format == MPV_FORMAT_STRING) lang = v->u.string;
        else if (!strcmp(key, "codec") && v->format == MPV_FORMAT_STRING) codec = v->u.string;
        else if (!strcmp(key, "title") && v->format == MPV_FORMAT_STRING) title = v->u.string;
        else if (!strcmp(key, "id") && v->format == MPV_FORMAT_INT64) id = v->u.int64;
        else if (!strcmp(key, "src-id") && v->format == MPV_FORMAT_INT64) src = v->u.int64;
        else if (!strcmp(key, "demux-channel-count") && v->format == MPV_FORMAT_INT64) ch = v->u.int64;
        else if (!strcmp(key, "external") && v->format == MPV_FORMAT_FLAG) ext = v->u.flag;
      }
      if (ext) continue;
      if (!strcmp(tipo, "audio") && nA < MAXA) {
        snprintf(rot[nA], sizeof rot[nA], "%s%s%s", title, title[0] ? " - " : "", codec);
        c[nA].idioma = lang; c[nA].codec = codec; c[nA].rotulo = rot[nA]; c[nA].canais = (int)ch;
        // Surround: mpv decodes DTS and TrueHD losslessly, so the file's main
        // track is not skipped for a lighter one (the Samsung player's rule).
        c[nA].dts = ajustes_mpv_audio() ? 0 : audioesc_dts_truehd(codec, rot[nA]);
        c[nA].pode = 1;                 // mpv decodes every audio codec itself
        c[nA].numero = (int)id - 1;     // the index the menu gets (nv_tpk_video_faixa)
        ids[nA++] = id;
      } else if (!strcmp(tipo, "sub") && src > 0 && nT < MKVFIX_OCULTAS &&
                 (!strcmp(codec, "ass") || !strcmp(codec, "ssa") || !strcmp(codec, "subrip") ||
                  !strcmp(codec, "webvtt") || !strcmp(codec, "text"))) {
        textos[nT++] = (uint64_t)src;
      }
    }
    if (nA) k = audioesc_escolher(c, nA, &o);
    if (atomic_load(&aidForcado) > 0) {
      char s[24];
      snprintf(s, sizeof s, "%d", atomic_load(&aidForcado));
      prop("aid", s);
      printf("[mpv] audio before playback (the track picked before the reopen): track %s\n", s);
    } else if (k >= 0) {
      char s[24];
      snprintf(s, sizeof s, "%lld", (long long)ids[k]);
      prop("aid", s);
      printf("[mpv] audio before playback (%s): track %lld %s, lang %s\n", audioesc_origem_nome(o),
             (long long)ids[k], rot[k], c[k].idioma[0] ? c[k].idioma : "-");
    } else {
      prop("aid", "auto");   // the last file's pick is not this one's
      printf("[mpv] audio before playback: the file's own pick (%d track(s), no rule matched)\n", nA);
    }
  }
  M.free_node_contents(&n);
  fflush(stdout);
  mkvfix_mpv_ocultas(textos, nT);
}

// mpv's line "the TV refused this video": once per open, the same file again
// at the same point, mpv decoding the video (event thread).
static void bindNoPrincipal(void);
static void recarregarSoft(void) {
  char ini[32];
  int ms = atomic_load(&posMs);
  if (!urlAberta[0] || atomic_load(&videoSoft)) return;
  if (ms <= 0) ms = ehResume ? resMs : iniMs;
  atomic_store(&videoSoft, 1);
  atomic_store(&recarregandoSoft, 1);
  bindNoPrincipal();   // MPV_ESPLUS_VIDEO=soft for this open
  snprintf(ini, sizeof ini, "%.3f", ms / 1000.0);
  prop("start", ms > 0 ? ini : "none");
  printf("[mpv] the TV refused this video: reopening at %.3f s, mpv decodes it\n", ms / 1000.0);
  fflush(stdout);
  etapa("note mpv-video-refused reopen at %d ms, mpv decodes", ms);
  cmd("loadfile", urlAberta, "replace", NULL);
}

// mpv's line "the TV refused this audio": mpv stepped its PCM ladder down;
// the same file again at the same point (up to 3 times per open).
static void recarregarAudio(void) {
  char ini[32];
  int ms = atomic_load(&posMs);
  if (!urlAberta[0] || atomic_fetch_add(&audioRecargas, 1) >= 3) return;
  if (ms <= 0) ms = ehResume ? resMs : iniMs;
  atomic_store(&recarregandoSoft, 1);   // not a new video for the app
  snprintf(ini, sizeof ini, "%.3f", ms / 1000.0);
  prop("start", ms > 0 ? ini : "none");
  printf("[mpv] the TV refused this audio format: reopening at %.3f s with fewer channels/bits\n", ms / 1000.0);
  fflush(stdout);
  etapa("note mpv-audio-refused reopen at %d ms", ms);
  cmd("loadfile", urlAberta, "replace", NULL);
}

// mpv's line "the TV did not take the new audio track": the same file again
// at the same point with the track mpv has now (up to 3 reopens per open,
// shared with the audio format ladder).
static void recarregarFaixa(void) {
  char ini[32];
  int ms = atomic_load(&posMs), aid = 0;
  char *v;
  if (!urlAberta[0] || atomic_fetch_add(&audioRecargas, 1) >= 3) return;
  v = M.get_property_string(mpv, "aid");
  if (v) { aid = atoi(v); M.free(v); }
  if (aid <= 0) return;
  if (ms <= 0) ms = ehResume ? resMs : iniMs;
  atomic_store(&aidForcado, aid);
  atomic_store(&recarregandoSoft, 1);   // not a new video for the app
  snprintf(ini, sizeof ini, "%.3f", ms / 1000.0);
  prop("start", ms > 0 ? ini : "none");
  printf("[mpv] the TV did not take the audio track change: reopening at %.3f s with track %d\n",
         ms / 1000.0, aid);
  fflush(stdout);
  etapa("note mpv-audio-track reopen at %d ms, track %d", ms, aid);
  cmd("loadfile", urlAberta, "replace", NULL);
}

static void diagnosticoAberto(void) {
  static const char *const p[] = { "current-vo", "current-ao", "hwdec-current", "video-codec", "audio-codec-name",
                                   "video-params/pixelformat", "audio-params/format", "audio-params/channel-count",
                                   "audio-params/samplerate", "file-format", "demuxer-cache-state/fw-bytes", NULL };
  for (int i = 0; p[i]; i++) {
    char *v = M.get_property_string(mpv, p[i]);
    printf("[mpv] %s = %s\n", p[i], v ? v : "(none)");
    if (v) M.free(v);
  }
  fflush(stdout);
}

// ---------------------------------------------------------------- events
enum { OBS_PAUSE = 1, OBS_CACHE_PAUSE, OBS_BUFFER, OBS_W, OBS_H, OBS_SID, OBS_EOF, OBS_SEEKING, OBS_DUR, OBS_CORE_IDLE };
static void *eventos(void *arg) {
  long long ultPos = 0, ultMem = 0;
  int pausaCache = 0, vw = 0, vh = 0;
  (void)arg;
  etapa("ok mpv-events thread tid %lu", fio());
  for (;;) {
    mpv_event *e = M.wait_event(mpv, 0.04);
    long long agora = agoraNs();
    if (e->event_id == MPV_EVENT_SHUTDOWN) { etapa("note mpv-shutdown event (mpv core is closing)"); break; }
    switch (e->event_id) {
      case MPV_EVENT_NONE: break;
      case MPV_EVENT_LOG_MESSAGE: {
        mpv_event_log_message *m = e->data;
        // libass's per-glyph font picks and the font folder listing: hundreds
        // of lines in a busy sign scene (--msg-level does not filter what a
        // client asked for).
        if (!strcmp(m->prefix, "sub/ass") && !strcmp(m->level, "v") &&
            (strstr(m->text, "fontselect:") || strstr(m->text, "Loading font file")))
          break;
        printf("[mpv] %s/%s: %s", m->prefix, m->level, m->text);
        if (strstr(m->text, "the TV refused this video") && !atomic_load(&videoSoft)) atomic_store(&recusaPend, 1);
        if (strstr(m->text, "the TV refused this audio")) atomic_store(&audioRecusaPend, 1);
        if (strstr(m->text, "the TV did not take the new audio track")) atomic_store(&faixaPend, 1);
        break;
      }
      case MPV_EVENT_HOOK: {
        mpv_event_hook *h = e->data;
        if (!strcmp(h->name, "on_preloaded")) antesDeEscolher();
        M.hook_continue(mpv, h->id);
        break;
      }
      case MPV_EVENT_START_FILE: etapa("ok mpv-start-file"); break;
      case MPV_EVENT_FILE_LOADED: {
        double d = 0;
        unsigned ms = (unsigned)(agora / 1000000LL) - abriuEmMs;
        M.get_property(mpv, "duration", MPV_FORMAT_DOUBLE, &d);
        atomic_store(&durMsA, (int)(d * 1000));
        if (atomic_exchange(&recarregandoSoft, 0)) {
          // The reopen after the TV refused the video: the same video for the app.
          printf("[mpv] reopened at the same point (%s, %u ms since the open)\n",
                 atomic_load(&videoSoft) ? "mpv decodes the video" : atomic_load(&aidForcado) > 0 ? "audio track kept" : "audio stepped down", ms);
          diagnosticoAberto();
          subAtraso();
          break;
        }
        etapa("ok mpv-prepare file loaded in %u ms, duration %.1f s", ms, d);
        printf("[mpv] file loaded in %u ms (%s), duration %.1f s\n", ms, urlLog, d);
        diagnosticoAberto();
        listarFaixas();
        subAtraso();   // Picture sync from the start, not only after a Style change
        if (!prontoEnviado) { prontoEnviado = 1; nv_tpk_video_evento(EV_PRONTO, (int)(d * 1000), 0); }
        if (iniPend) {
          iniPend = 0;
          if (iniPct > 0) {
            // mpv opened at the percent: the point in ms now that the length is known.
            iniMs = (int)(d * iniPct * 10.0);
            printf("[mpv] opened at the saved point %.2f %% = %.1f s\n", iniPct, iniMs / 1000.0);
          }
          nv_tpk_video_evento(EV_INICIO, iniMs, 0);
        }
        break;
      }
      case MPV_EVENT_VIDEO_RECONFIG: {
        // esplus = the TV's video plane; esplus-gl = the TV decodes, mpv draws;
        // anything else (yuv420p10 for Hi10P...) = mpv decodes and draws.
        char *pf = M.get_property_string(mpv, "video-params/pixelformat");
        int gl = pf && strcmp(pf, "esplus") != 0;
        if (gl != atomic_load(&mpvDesenha)) {
          atomic_store(&mpvDesenha, gl);
          printf("[mpv] video drawn by %s (%s)\n",
                 !gl ? "the TV's video plane" : !strcmp(pf, "esplus-gl") ? "mpv (the TV decodes)" : "mpv (mpv decodes, software)",
                 pf ? pf : "?");
          subAtraso();
        }
        if (pf && strcmp(pf, "esplus") && strcmp(pf, "esplus-gl")) {
          // mpv decodes (Hi10P): the download thread read ahead as fast as it
          // could (62 s, half a core of HTTPS and parsing) while the decoder
          // needed all four cores (S95C 2026-12-08). 30 s ahead, then it only
          // keeps up.
          prop("cache-secs", "30");
          atomic_store(&mpvSoft, 1);
          printf("[mpv] mpv decodes this video: read-ahead capped at 30 s\n");
        }
        if (pf) M.free(pf);
        break;
      }
      case MPV_EVENT_PLAYBACK_RESTART:
        if (buscaAlvoMs >= 0) { nv_tpk_video_evento(EV_BUSCOU, buscaAlvoMs, 0); buscaAlvoMs = -1; }
        if (!tocandoEnviado && !atomic_load(&pausadoA)) {
          tocandoEnviado = 1;
          etapa("ok mpv-first-position");
          nv_tpk_video_evento(EV_TOCANDO, 0, 0);
          memoriaLinha();
        }
        if (resPend) {
          resPend = 0;
          if (resPausado) { prop("pause", "yes"); nv_tpk_video_evento(EV_PAUSADO, 1, 0); }
          prop("mute", "no");
          nv_tpk_video_evento(EV_RETOMADA, resMs, resPausado);
        }
        break;
      case MPV_EVENT_END_FILE: {
        mpv_event_end_file *f = e->data;
        printf("[mpv] end of file: reason %d error %d (%s)\n", f->reason, f->error,
               f->error < 0 && M.error_string ? M.error_string(f->error) : "-");
        fflush(stdout);
        etapa("note mpv-end-file reason %d error %d", f->reason, f->error);
        if (f->reason == MPV_END_FILE_REASON_EOF) nv_tpk_video_evento(EV_FIM, 0, 0);
        else if (f->reason == MPV_END_FILE_REASON_ERROR) nv_tpk_video_evento(EV_ERRO, f->error, 1);
        atomic_store(&tocandoA, 0);
        break;
      }
      case MPV_EVENT_PROPERTY_CHANGE: {
        mpv_event_property *p = e->data;
        if (e->reply_userdata == OBS_PAUSE && p->format == MPV_FORMAT_FLAG) {
          int pa = *(int *)p->data;
          atomic_store(&pausadoA, pa);
          if (tocandoEnviado) nv_tpk_video_evento(pa ? EV_PAUSADO : EV_TOCANDO, pa ? 1 : 0, 0);
        } else if (e->reply_userdata == OBS_CACHE_PAUSE && p->format == MPV_FORMAT_FLAG) {
          pausaCache = *(int *)p->data;
          if (!pausaCache) nv_tpk_video_evento(EV_BUFFER, 100, 0);
        } else if (e->reply_userdata == OBS_BUFFER && p->format == MPV_FORMAT_INT64) {
          if (pausaCache) nv_tpk_video_evento(EV_BUFFER, (int)*(int64_t *)p->data, 0);
        } else if ((e->reply_userdata == OBS_W || e->reply_userdata == OBS_H) && p->format == MPV_FORMAT_INT64) {
          if (e->reply_userdata == OBS_W) vw = (int)*(int64_t *)p->data; else vh = (int)*(int64_t *)p->data;
          if (vw > 0 && vh > 0) nv_tpk_video_evento(EV_TAMANHO, vw, vh);
        } else if (e->reply_userdata == OBS_SID) {
          int tem = p->format == MPV_FORMAT_INT64 && *(int64_t *)p->data > 0;
          atomic_store(&temLegenda, tem);
          atomic_store(&sidAtual, tem ? (int)*(int64_t *)p->data : 0);
        } else if (e->reply_userdata == OBS_DUR && p->format == MPV_FORMAT_DOUBLE) {
          atomic_store(&durMsA, (int)(*(double *)p->data * 1000));
        }
        break;
      }
      default:
        if (M.event_name) printf("[mpv] event %s\n", M.event_name(e->event_id));
        break;
    }
    if (atomic_exchange(&recusaPend, 0)) recarregarSoft();
    if (atomic_exchange(&audioRecusaPend, 0)) recarregarAudio();
    if (atomic_exchange(&faixaPend, 0)) recarregarFaixa();
    // Nothing playing 10 s after the open: where every thread waits (only
    // /proc reads: a stuck mpv core would block any mpv call here).
    if (!tocandoEnviado && !fiosDespejados && abriuEmMs && atomic_load(&ativoSessao) &&
        (unsigned)(agora / 1000000LL) - abriuEmMs >= 10000u) {
      fiosDespejados = 1;
      fiosDespejar("nothing is playing 10 s after the open");
    }
    if (tocandoEnviado && atomic_load(&ativoSessao) && agora - cargaT >= 5000000000LL) cargaLinha();
    // Position: 25 times a second while playing (the subtitle and seek bar clock).
    if (tocandoEnviado && agora - ultPos >= 40000000LL) {
      double t = -1;
      long long a = agoraNs();
      ultPos = agora;
      if (M.get_property(mpv, "time-pos", MPV_FORMAT_DOUBLE, &t) >= 0 && t >= 0) {
        long long b = agoraNs();
        int ms = (int)(t * 1000);
        atomic_store(&posMs, ms);
        nv_tpk_video_posicao(ms, 0, (int)((b - a) / 1000000LL), (a + b) / 2);
      }
    }
    if (agora - ultMem >= 1000000000LL && atomic_load(&ativoSessao) && tocandoEnviado) { ultMem = agora; memoriaLinha(); }
    fflush(stdout);
  }
  logMpv("event thread ended");
  return NULL;
}

// ---------------------------------------------------------------- render
static GLuint fbo, fboTex, prog, vbo;
static GLint uTex;
static int fboW, fboH;
static void atualizou(void *ctx) { (void)ctx; atomic_store(&quadroNovo, 1); }
// EGL 1.4 need not return core GLES functions: fall back to the loaded libGLESv2.
static void *procGl(void *ctx, const char *nome) {
  void *p = NULL;
  static int faltas;
  static void *gles;
  (void)ctx;
  if (!gles) gles = dlopen("libGLESv2.so.2", RTLD_NOW | RTLD_NOLOAD);
  if (!gles) gles = dlopen("libGLESv2.so", RTLD_NOW | RTLD_NOLOAD);
  if (gles) p = dlsym(gles, nome);
  if (!p && tpkEgl.GetProcAddress) p = tpkEgl.GetProcAddress(nome);
  if (!p && faltas++ < 40) printf("[mpv] GL function %s not found\n", nome);
  return p;
}
static int criarRender(void) {
  mpv_opengl_init_params gl = { .get_proc_address = procGl, .get_proc_address_ctx = NULL };
  int adv = 1;
  /* The gpu renderer, not gpu-next: esplus puts the video on the hardware
   * plane through hwdec overlay mode (overlay_frame), which only the gpu
   * renderer drives. Newer mpv (the mpvNova base) picks gpu-next for libmpv
   * by default, and gpu-next crashed on the first esplus frame. KhooLy's mpv
   * fell back to gpu by itself (gpu-next only with vo=gpu-next). An older
   * libmpv without MPV_RENDER_PARAM_RENDERER ignores the unknown param. */
  mpv_render_param ps[] = {
    { MPV_RENDER_PARAM_API_TYPE, (void *)MPV_RENDER_API_TYPE_OPENGL },
    { MPV_RENDER_PARAM_OPENGL_INIT_PARAMS, &gl },
    { MPV_RENDER_PARAM_ADVANCED_CONTROL, &adv },
#ifdef MPV_RENDER_RENDERER_GPU
    { MPV_RENDER_PARAM_RENDERER, (void *)MPV_RENDER_RENDERER_GPU },
#endif
    { 0, NULL } };
  int r = M.render_context_create(&rc, mpv, ps);
  etapa("%s mpv-render-context GLES%d -> %d %s (app thread tid %lu)", r >= 0 ? "ok" : "fail", tpk_gles_versao(), r,
        r < 0 && M.error_string ? M.error_string(r) : "", fio());
  if (r < 0) { rc = NULL; return 0; }
  M.render_context_set_update_callback(rc, atualizou, NULL);
  gfx_estado_externo();
  { // 10-bit video drawn by mpv (Hi10P): with 16-bit textures the GPU converts
    // it; without, mpv converts each frame on the CPU first.
    const char *ext = (const char *)glGetString(GL_EXTENSIONS);
    printf("[mpv] GPU 16-bit textures (GL_EXT_texture_norm16, 10-bit video): %s\n",
           !ext ? "unknown (no GL extension list)" : strstr(ext, "GL_EXT_texture_norm16") ? "yes" :
           "no: 10-bit video is converted on the CPU");
    fflush(stdout); }
  return 1;
}

// GL state the app keeps across mpv's render: restored after.
typedef struct { GLint fb, prog, ab, eab, tex, at, vp[4]; GLboolean blend, scissor, depth, cull; GLint bsrc, bdst, bsrcA, bdstA; } EstadoGl;
static void salvar(EstadoGl *s) {
  glGetIntegerv(GL_FRAMEBUFFER_BINDING, &s->fb); glGetIntegerv(GL_CURRENT_PROGRAM, &s->prog);
  glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &s->ab); glGetIntegerv(GL_ELEMENT_ARRAY_BUFFER_BINDING, &s->eab);
  glGetIntegerv(GL_ACTIVE_TEXTURE, &s->at); glGetIntegerv(GL_TEXTURE_BINDING_2D, &s->tex);
  glGetIntegerv(GL_VIEWPORT, s->vp);
  s->blend = glIsEnabled(GL_BLEND); s->scissor = glIsEnabled(GL_SCISSOR_TEST);
  s->depth = glIsEnabled(GL_DEPTH_TEST); s->cull = glIsEnabled(GL_CULL_FACE);
  glGetIntegerv(GL_BLEND_SRC_RGB, &s->bsrc); glGetIntegerv(GL_BLEND_DST_RGB, &s->bdst);
  glGetIntegerv(GL_BLEND_SRC_ALPHA, &s->bsrcA); glGetIntegerv(GL_BLEND_DST_ALPHA, &s->bdstA);
}
// Everything else mpv's GLES3 renderer may leave behind (S95C 2026-12-05: a
// SIGSEGV right after the first mpv render, on the app thread). A pixel-store
// row length or a bound PIXEL_UNPACK buffer makes Nuvio's next glTexImage /
// glTexSubImage read past its own data; a bound VAO or sampler, or a vertex
// input left enabled, changes Nuvio's draws. Back to GL defaults, the state
// gfx.c assumes. GLES3 entry points are resolved at run time (GLES2 headers).
#define NV_GL_PIXEL_PACK_BUFFER   0x88EB
#define NV_GL_PIXEL_UNPACK_BUFFER 0x88EC
#define NV_GL_UNPACK_ROW_LENGTH   0x0CF2
#define NV_GL_UNPACK_SKIP_ROWS    0x0CF3
#define NV_GL_UNPACK_SKIP_PIXELS  0x0CF4
#define NV_GL_UNPACK_IMAGE_HEIGHT 0x806E
#define NV_GL_UNPACK_SKIP_IMAGES  0x806D
#define NV_GL_PACK_ROW_LENGTH     0x0D02
#define NV_GL_PACK_SKIP_ROWS      0x0D03
#define NV_GL_PACK_SKIP_PIXELS    0x0D04
#define NV_GL_UNIFORM_BUFFER      0x8A11
static void glLimpo(void) {
  static int pronto;
  static void (*bindVao)(GLuint);
  static void (*bindSampler)(GLuint, GLuint);
  static GLint maxAttr = 8;
  int gles3 = tpk_gles_versao() >= 3;
  if (!pronto) {
    pronto = 1;
    if (gles3) {
      *(void **)&bindVao = procGl(NULL, "glBindVertexArray");
      *(void **)&bindSampler = procGl(NULL, "glBindSampler");
    }
    glGetIntegerv(GL_MAX_VERTEX_ATTRIBS, &maxAttr);
    if (maxAttr > 16) maxAttr = 16;
    printf("[mpv] GL reset after render: gles%d vao=%s sampler=%s attribs=%d\n", gles3 ? 3 : 2,
           bindVao ? "yes" : "no", bindSampler ? "yes" : "no", (int)maxAttr);
    fflush(stdout);
  }
  glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
  glPixelStorei(GL_PACK_ALIGNMENT, 4);
  if (gles3) {
    glPixelStorei(NV_GL_UNPACK_ROW_LENGTH, 0); glPixelStorei(NV_GL_UNPACK_SKIP_ROWS, 0);
    glPixelStorei(NV_GL_UNPACK_SKIP_PIXELS, 0); glPixelStorei(NV_GL_UNPACK_IMAGE_HEIGHT, 0);
    glPixelStorei(NV_GL_UNPACK_SKIP_IMAGES, 0);
    glPixelStorei(NV_GL_PACK_ROW_LENGTH, 0); glPixelStorei(NV_GL_PACK_SKIP_ROWS, 0);
    glPixelStorei(NV_GL_PACK_SKIP_PIXELS, 0);
    glBindBuffer(NV_GL_PIXEL_UNPACK_BUFFER, 0);
    glBindBuffer(NV_GL_PIXEL_PACK_BUFFER, 0);
    glBindBuffer(NV_GL_UNIFORM_BUFFER, 0);
    if (bindVao) bindVao(0);
    if (bindSampler) for (GLuint u = 0; u < 8; u++) bindSampler(u, 0);
  }
  for (GLint i = 0; i < maxAttr; i++) glDisableVertexAttribArray((GLuint)i);
  for (GLuint u = 7; u >= 3; u--) { glActiveTexture(GL_TEXTURE0 + u); glBindTexture(GL_TEXTURE_2D, 0); }
  glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
  glDepthMask(GL_TRUE);
  glDisable(GL_STENCIL_TEST);
  glDisable(GL_POLYGON_OFFSET_FILL);
  glFrontFace(GL_CCW);
  while (glGetError() != GL_NO_ERROR) {}   // leave no stale error for gfx.c
}
static void restaurar(const EstadoGl *s) {
  glLimpo();
  glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)s->fb);
  glViewport(s->vp[0], s->vp[1], s->vp[2], s->vp[3]);
  if (s->blend) glEnable(GL_BLEND); else glDisable(GL_BLEND);
  if (s->scissor) glEnable(GL_SCISSOR_TEST); else glDisable(GL_SCISSOR_TEST);
  if (s->depth) glEnable(GL_DEPTH_TEST); else glDisable(GL_DEPTH_TEST);
  if (s->cull) glEnable(GL_CULL_FACE); else glDisable(GL_CULL_FACE);
  glBlendFuncSeparate((GLenum)s->bsrc, (GLenum)s->bdst, (GLenum)s->bsrcA, (GLenum)s->bdstA);
  gfx_estado_externo();
  glActiveTexture((GLenum)s->at);
}
static int programa(void) {
  static const char *vs = "attribute vec2 p; varying vec2 t; void main(){ t = vec2(p.x * 0.5 + 0.5, 0.5 - p.y * 0.5); gl_Position = vec4(p, 0.0, 1.0); }";
  static const char *fs = "precision mediump float; varying vec2 t; uniform sampler2D s; void main(){ gl_FragColor = texture2D(s, t); }";
  static const float q[] = { -1, -1, 1, -1, -1, 1, 1, 1 };
  GLuint v = glCreateShader(GL_VERTEX_SHADER), f = glCreateShader(GL_FRAGMENT_SHADER);
  GLint ok = 0;
  glShaderSource(v, 1, &vs, NULL); glCompileShader(v);
  glShaderSource(f, 1, &fs, NULL); glCompileShader(f);
  prog = glCreateProgram();
  glAttachShader(prog, v); glAttachShader(prog, f);
  glBindAttribLocation(prog, 0, "p");
  glLinkProgram(prog);
  glGetProgramiv(prog, GL_LINK_STATUS, &ok);
  if (!ok) { logMpv("overlay program failed"); prog = 0; return 0; }
  uTex = glGetUniformLocation(prog, "s");
  glGenBuffers(1, &vbo);
  glBindBuffer(GL_ARRAY_BUFFER, vbo);
  glBufferData(GL_ARRAY_BUFFER, sizeof q, q, GL_STATIC_DRAW);
  return 1;
}

// app.c, app thread, every frame: mpv's requests to the drawing thread are
// answered even while the video is not on screen (the load screen, menus).
// Only video_mpv_desenhar answered them, so a request made during the load
// waited for ever (Hi10P's first picture, S95C 2026-12-08). A picture mpv has
// ready stays flagged for video_mpv_desenhar to draw.
static long long ultDesenhoNs;
void video_mpv_vigiar(void) {
  EstadoGl s;
  uint64_t f;
  if (!rc || !atomic_load(&quadroNovo)) return;
  if (agoraNs() - ultDesenhoNs < 100000000LL) return;   // the video is on screen: the draw answers
  salvar(&s);
  f = M.render_context_update(rc);
  restaurar(&s);
  if (!(f & MPV_RENDER_UPDATE_FRAME)) atomic_store(&quadroNovo, 0);
}

// player.c, app thread, over the video hole (where the subtitles go): mpv's
// OSD/subtitle layer (transparent elsewhere, the video rect cleared to 0 so the
// plane shows), premultiplied, drawn over the frame.
void video_mpv_desenhar(void) {
  static unsigned quadros, logado;
  EstadoGl s;
  GLint vp[4];
  if (!rc || !atomic_load(&ativoSessao)) return;
  ultDesenhoNs = agoraNs();
  queda_vigiar();
  MIGALHA("crumb mpv-draw %d: enter", 5 - migalhas);
  glGetIntegerv(GL_VIEWPORT, vp);
  salvar(&s);
  if (fboW != vp[2] || fboH != vp[3] || !fbo) {
    if (!fbo) { glGenFramebuffers(1, &fbo); glGenTextures(1, &fboTex); }
    fboW = vp[2]; fboH = vp[3];
    glBindTexture(GL_TEXTURE_2D, fboTex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, fboW, fboH, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, fboTex, 0);
    { GLenum st = glCheckFramebufferStatus(GL_FRAMEBUFFER);
      printf("[mpv] overlay FBO %dx%d status 0x%x\n", fboW, fboH, st); fflush(stdout); }
    glClearColor(0, 0, 0, 0); glClear(GL_COLOR_BUFFER_BIT);
    atomic_store(&quadroNovo, 1);
  }
  if (atomic_exchange(&quadroNovo, 0) && (M.render_context_update(rc) & MPV_RENDER_UPDATE_FRAME)) {
    mpv_opengl_fbo f = { .fbo = (int)fbo, .w = fboW, .h = fboH, .internal_format = 0 };
    int naoFlip = 0, bloq = 0;
    mpv_render_param ps[] = {
      { MPV_RENDER_PARAM_OPENGL_FBO, &f },
      { MPV_RENDER_PARAM_FLIP_Y, &naoFlip },
      { MPV_RENDER_PARAM_BLOCK_FOR_TARGET_TIME, &bloq },
      { 0, NULL } };
    MIGALHA("crumb mpv-draw: render begin");
    int r = M.render_context_render(rc, ps);
    MIGALHA("crumb mpv-draw: render returned %d", r);
    if (r < 0 && logado++ < 5) printf("[mpv] render failed: %d\n", r);
    restaurar(&s);
    MIGALHA("crumb mpv-draw: GL restored");
    salvar(&s);
    if (++quadros == 1) etapa("ok mpv-first-render %dx%d", fboW, fboH);
  }
  if (!prog && !programa()) { restaurar(&s); return; }
  glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)s.fb);
  glViewport(vp[0], vp[1], vp[2], vp[3]);
  glDisable(GL_SCISSOR_TEST);
  glEnable(GL_BLEND);
  glBlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
  glUseProgram(prog);
  glActiveTexture(GL_TEXTURE0);
  glBindTexture(GL_TEXTURE_2D, fboTex);
  glUniform1i(uTex, 0);
  glBindBuffer(GL_ARRAY_BUFFER, vbo);
  glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, (const void *)0);
  glEnableVertexAttribArray(0);
  MIGALHA("crumb mpv-draw: quad draw");
  glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
  restaurar(&s);
  MIGALHA("crumb mpv-draw: done");
  if (migalhas > 0) migalhas--;
}

// ---------------------------------------------------------------- subtitles
// Playback > Subtitles > Style while mpv plays (faixas.c). libmpv carries
// mpvNova's libass 40dd004 + libass-nv; both values below are read when mpv
// makes a subtitle renderer (each track load), so a change reloads the track.
//   Render resolution: Full = libass as mpvNova runs it; Optimized = the
//     split render, soft pass (blurred borders, glows, drawings) at 50 %
//     (MPV_NV_ASS_SPLIT, mpv sub/sd_ass.c).
//   mpv ASS rendering: mpvNova's mode, LIBASS_EXPERIMENTAL_EDGES 1 Performance
//     (its default) / 2 Ultra / 0 Off (assperf AP_MPVASS).
static void legendaEnv(void) {
  char m[4];
  snprintf(m, sizeof m, "%d", assperf_get(AP_MPVASS));
  setenv("LIBASS_EXPERIMENTAL_EDGES", m, 1);
  setenv("MPV_NV_ASS_SPLIT", assperf_get(AP_ESCALA) == AP_RES_TOTAL ? "0" : "1", 1);
}
static void escalaTexto(char *b, size_t n) { snprintf(b, n, "%.2f", assperf_get(AP_ASSTAM) / 100.0); }
// Size row (dialogue size, %) -> mpv's sub-scale, live.
void video_mpv_legenda_escala(void) {
  char s[16];
  if (!mpv) return;
  escalaTexto(s, sizeof s);
  prop("sub-scale", s);
}
// Render resolution / ASS rendering rows: the same track again, so mpv makes
// a new renderer that reads the new values.
void video_mpv_legenda_recarregar(void) {
  char s[16];
  int sid = atomic_load(&sidAtual);
  if (!mpv) return;
  legendaEnv();
  printf("[mpv] subtitles: render %s, ASS mode %d; reloading track %d\n",
         assperf_get(AP_ESCALA) == AP_RES_TOTAL ? "Full" : "Optimized", assperf_get(AP_MPVASS), sid);
  fflush(stdout);
  if (sid <= 0) return;
  prop("sid", "no");
  snprintf(s, sizeof s, "%d", sid);
  prop("sid", s);
}

// ---------------------------------------------------------------- create
static void bindNoPrincipal(void) {
  // mpv fork nuvio/esplus-khooly (tizen_esplus.c): KhooLy's original unless a
  // switch is on. BIND and SERIAL are read when the esplus session starts
  // (each open), SIZECHECK once per process (first esplus load).
  if (ajustes_mpv_bind_mpv()) {
    setenv("MPV_ESPLUS_BIND", "mpv", 1);
    unsetenv("MPV_ESPLUS_RUNNER");
  } else {
    char hex[32];
    snprintf(hex, sizeof hex, "%lx", (unsigned long)(uintptr_t)tpk_principal_rodar);
    setenv("MPV_ESPLUS_RUNNER", hex, 1);
    setenv("MPV_ESPLUS_BIND", "main", 1);
  }
  setenv("MPV_ESPLUS_SERIAL", ajustes_mpv_serial() ? "1" : "0", 1);
  setenv("MPV_ESPLUS_SIZECHECK", ajustes_mpv_tamanho() ? "1" : "0", 1);
  { char pr[4]; snprintf(pr, sizeof pr, "%d", ajustes_mpv_probe()); setenv("MPV_ESPLUS_DECODED", pr, 1); }
  // soft: this file is reopened after the TV refused its video (recusaTv):
  // mpv decodes it.
  setenv("MPV_ESPLUS_VIDEO", atomic_load(&videoSoft) ? "soft" : ajustes_mpv_video_gl() ? "gl" : "plane", 1);
  setenv("MPV_ESPLUS_GLBUF", ajustes_mpv_glbuf() == 1 ? "copy" : ajustes_mpv_glbuf() == 2 ? "scale" : "ref", 1);
  // KhooLy's libmpv tries gpu-next (libplacebo) first for OpenGL; this app
  // was built and tested on the gpu renderer, so it stays on it.
  setenv("MPV_RENDER_RENDERER", "gpu", 1);
  setenv("MPV_ESPLUS_HDR10PLUS", ajustes_mpv_hdr10p() ? "1" : "0", 1);
  // Hi10P (10-bit H.264, decoded by mpv on the CPU): no deblocking, read by
  // mpv's vd_lavc at the first picture. FFmpeg has no 32-bit Arm NEON for
  // 10-bit H.264, and four cores fell to 10-14 fps in busy scenes (S95C
  // 2026-12-08). The "Hi10P deblocking" setting (Off by default) turns it
  // back on. Until that NEON exists; then back to "nonref" like the rest.
  setenv("MPV_NV_HI10_NODEBLOCK", ajustes_mpv_deblock() ? "0" : "1", 1);
  setenv("MPV_ESPLUS_AUDIO", ajustes_mpv_audio() ? "surround" : "stereo", 1);
  // Subtitle blocks from the bytes mpv downloads (mkvfix.c), read by mpv at
  // each open.
  { char hex[32];
    snprintf(hex, sizeof hex, "%lx", (unsigned long)(uintptr_t)mkvfix_mpv_tap);
    setenv("MPV_STREAM_TAP", hex, 1); }
  legendaEnv();
}

static int criar(void) {
  char b[64];
  int64_t wid;
  const char *arte = getenv("NUVIO_TPK_ARTE");
  if (mpv) return 1;
  if (!carregar()) return 0;
  // S95C: the mpv crashes were in mpv's threads ("core", "vo") with no record:
  // CoreCLR's handler was on top. From here on ours is put back every 2 ms.
  queda_vigia_rapida();
  mpvTamanho(&telaW, &telaH);
  bindNoPrincipal();
  etapa("begin mpv-create");
  mpv = M.create();
  if (!mpv) { etapa("fail mpv-create"); return 0; }
  wid = (int64_t)(intptr_t)mpvJanela();
  M.set_option(mpv, "wid", MPV_FORMAT_INT64, &wid);
  opcao("vo", "libmpv");
  opcao("ao", "esplus");
  opcao("vd-queue-enable", "yes");
  opcao("vd-queue-max-secs", "2");
  opcao("gapless-audio", "no");
  opcao("hr-seek", "no");
  opcao("background-color", "#00000000");
  opcao("sub-font-provider", "none");
  { char sc[16]; escalaTexto(sc, sizeof sc); opcao("sub-scale", sc); }   // Style > Size
  // The app's font folder (res/fonts, 7 MB: Noto Naskh, the CJK subset, Inter,
  // Roboto...), as the app's own libass reads it. Was res/art itself: libass
  // tried ~40 pictures and text files as fonts, once per renderer (07/12/2026
  // log: a 400 ms stall when the subtitles came on, and no fallback fonts).
  if (arte) {
    char fd[512];
    size_t n = strlen(arte);
    snprintf(fd, sizeof fd, "%s%s../fonts", arte, n && arte[n - 1] == '/' ? "" : "/");
    opcao("sub-fonts-dir", fd); opcao("osd-fonts-dir", fd);
  }
  opcao("osd-level", "0");             // Nuvio draws its own OSD
  opcao("input-default-bindings", "no");
  opcao("input-vo-keyboard", "no");
  opcao("keep-open", "no");
  opcao("idle", "yes");
  opcao("terminal", "no");
  // libass's per-glyph "fontselect" lines (hundreds a second in a busy sign
  // scene, on the drawing thread) stay out; its info lines stay.
  opcao("msg-level", "all=v,sub/ass=info");
  opcao("network-timeout", "30");
  opcao("cache", "yes");
  // HTTPS trust (S95C 2026-12-05: every stream failed "certificate is not
  // correctly signed by the trusted CA": the fork gives FFmpeg's mbedTLS a CA
  // file only on Android). First the Mozilla bundle tools/tpk.sh packs as
  // res/mpv-ca.pem (known to parse: one bad cert in a file fails the whole
  // load in mbedTLS), then the TV's own stores. Verification stays on.
  {
    static char ca[600];
    const char *tv[] = { "/opt/share/cert-svc/ca-certificate.crt", "/etc/ssl/certs/ca-certificates.crt",
                         "/etc/ssl/ca-bundle.pem", "/etc/pki/tls/certs/ca-bundle.crt", NULL };
    ca[0] = 0;
    if (arte) { snprintf(ca, sizeof ca, "%s/../mpv-ca.pem", arte); if (access(ca, R_OK) != 0) ca[0] = 0; }
    for (int i = 0; !ca[0] && tv[i]; i++) if (access(tv[i], R_OK) == 0) snprintf(ca, sizeof ca, "%s", tv[i]);
    if (ca[0]) { opcao("tls-ca-file", ca); opcao("tls-verify", "yes"); }
    etapa("%s mpv-tls ca-file %s", ca[0] ? "ok" : "fail", ca[0] ? ca : "(none found: https will fail)");
  }
  if (M.request_log_messages) M.request_log_messages(mpv, "v");
  { int r = M.initialize(mpv);
    etapa("%s mpv-initialize -> %d (tid %lu, wid %p, window %dx%d)", r >= 0 ? "ok" : "fail", r, fio(),
          mpvJanela(), telaW, telaH);
    if (r < 0) { M.terminate_destroy(mpv); mpv = NULL; return 0; } }
  if (!criarRender()) { M.terminate_destroy(mpv); mpv = NULL; return 0; }
  M.observe_property(mpv, OBS_PAUSE, "pause", MPV_FORMAT_FLAG);
  M.observe_property(mpv, OBS_CACHE_PAUSE, "paused-for-cache", MPV_FORMAT_FLAG);
  M.observe_property(mpv, OBS_BUFFER, "cache-buffering-state", MPV_FORMAT_INT64);
  M.observe_property(mpv, OBS_W, "video-params/w", MPV_FORMAT_INT64);
  M.observe_property(mpv, OBS_H, "video-params/h", MPV_FORMAT_INT64);
  M.observe_property(mpv, OBS_SID, "sid", MPV_FORMAT_INT64);
  M.observe_property(mpv, OBS_DUR, "duration", MPV_FORMAT_DOUBLE);
  // Before mpv picks the tracks: the app's audio order and the subtitle tap.
  if (M.hook_add && M.hook_continue) M.hook_add(mpv, 0, "on_preloaded", 0);
  else logMpv("mpv_hook_add missing: the audio track is picked after the start");
  if (pthread_create(&fioEventos, NULL, eventos, NULL) == 0) pthread_detach(fioEventos);
  snprintf(b, sizeof b, "%d", telaW);
  (void)b;
  return 1;
}

// ---------------------------------------------------------------- host API
// Same contract as tizen-tpk/Video.cs: headers are "Name: value" lines;
// X-Nuvio-Start / X-Nuvio-Resume / X-Nuvio-Prebuffer never go to the network.
/* What HDR mode the TV is actually in, from libavoc (the TV's picture
 * service, over D-Bus): avoc_get_hdr_status(int *) and avoc_get_hdr_type(int *)
 * take only the result pointer (S95C libavoc.so disassembly, 2026-12-08). The
 * raw numbers are logged every 5 s while mpv plays when they change, and once
 * a minute anyway; the meaning of each type number is learned from an SDR, an
 * HDR10 and an HDR10+ file. Its own thread: a D-Bus call may wait. */
static void *hdrTvFio(void *arg) {
  void *lib;
  int (*st)(int *), (*ty)(int *);
  int ultS = -999, ultT = -999, ultRs = -999, ultRt = -999;
  long long ultLog = 0;
  (void)arg;
  lib = dlopen("libavoc.so", RTLD_NOW | RTLD_LOCAL);
  if (!lib) { printf("[mpv] TV HDR mode: libavoc.so not loaded (%s)\n", dlerror()); fflush(stdout); return NULL; }
  st = (int (*)(int *))dlsym(lib, "avoc_get_hdr_status");
  ty = (int (*)(int *))dlsym(lib, "avoc_get_hdr_type");
  if (!st || !ty) { printf("[mpv] TV HDR mode: libavoc.so has no avoc_get_hdr_status/type\n"); fflush(stdout); return NULL; }
  for (;;) {
    int s = -1, t = -1, rs, rt;
    long long a, b;
    sleep(5);
    if (!atomic_load(&ativoSessao) || atomic_load(&posMs) <= 0) { ultS = ultT = -999; continue; }
    a = agoraNs();
    rs = st(&s);
    rt = ty(&t);
    b = agoraNs();
    if (s != ultS || t != ultT || rs != ultRs || rt != ultRt || b - ultLog >= 60000000000LL) {
      printf("[mpv] TV HDR mode: status %d (return %d), type %d (return %d), %lld ms\n",
             s, rs, t, rt, (b - a) / 1000000LL);
      fflush(stdout);
      ultS = s; ultT = t; ultRs = rs; ultRt = rt; ultLog = b;
    }
  }
  return NULL;
}
static void startHdrTv(void) {
  static int iniciado;
  pthread_t t;
  if (iniciado) return;
  iniciado = 1;
  if (pthread_create(&t, NULL, hdrTvFio, NULL) == 0) pthread_detach(t);
}

static void mAbrir(const char *url, const char *cab) {
  char campos[4096] = "", ua[512] = "";
  size_t usado = 0;
  int cache = ajustes_mpv_cache();
  atomic_fetch_add(&geracao, 1);
  prontoEnviado = tocandoEnviado = 0; resPend = iniPend = 0; buscaAlvoMs = -1; ehResume = 0; iniPct = 0;
  atomic_store(&posMs, 0); atomic_store(&pausadoA, 0);
  atomic_store(&videoSoft, 0); atomic_store(&recusaPend, 0); atomic_store(&recarregandoSoft, 0);
  atomic_store(&audioRecusaPend, 0); atomic_store(&audioRecargas, 0);
  atomic_store(&faixaPend, 0); atomic_store(&aidForcado, 0); atomic_store(&mpvSoft, 0);
  fiosDespejados = 0; cargaT = 0; cargaAntN = 0;
  snprintf(urlAberta, sizeof urlAberta, "%s", url ? url : "");
  mkvfix_mpv_tap_limpar();   // the subtitle tap starts over with this file
  if (!criar()) { nv_tpk_video_evento(EV_ERRO, -1, 2); return; }
  for (const char *p = cab ? cab : ""; *p;) {
    size_t n = strcspn(p, "\r\n");
    const char *dois = memchr(p, ':', n);
    if (dois) {
      size_t nk = (size_t)(dois - p);
      const char *v = dois + 1;
      size_t nv;
      while (*v == ' ' && v < p + n) v++;
      nv = (size_t)(p + n - v);
      if (nk == 13 && !strncmp(p, "X-Nuvio-Start", 13)) { iniMs = atoi(v); iniPend = iniMs > 0; }
      else if (nk == 16 && !strncmp(p, "X-Nuvio-StartPct", 16)) {
        iniPct = atof(v); iniMs = 0; iniPend = iniPct > 0 && iniPct < 100;
        if (!iniPend) iniPct = 0;
      }
      else if (nk == 14 && !strncmp(p, "X-Nuvio-Resume", 14)) {
        resMs = atoi(v); resPausado = 0; ehResume = 1; resPend = 1;
        { const char *c = memchr(v, ',', nv); if (c) resPausado = atoi(c + 1) == 1; }
      } else if (nk >= 8 && !strncmp(p, "X-Nuvio-", 8)) { /* prebuffer etc.: Samsung only */ }
      else if (nk == 10 && !strncasecmp(p, "User-Agent", 10)) snprintf(ua, sizeof ua, "%.*s", (int)nv, v);
      else if (usado + n + 2 < sizeof campos) {
        // mpv's list separator is ','; a value with a comma would split: escape not supported, so skip it.
        if (memchr(v, ',', nv)) printf("[mpv] header %.*s has a comma: not sent\n", (int)nk, p);
        else { if (usado) campos[usado++] = ','; memcpy(campos + usado, p, n); usado += n; campos[usado] = 0; }
      }
    }
    p += n; while (*p == '\r' || *p == '\n') p++;
  }
  prop("http-header-fields", campos);
  prop("user-agent", ua[0] ? ua : "Mozilla/5.0 (SMART-TV; Linux; Tizen) Nuvio");
  prop("demuxer-max-bytes", cache == 0 ? "32MiB" : cache == 1 ? "64MiB" : "150MiB");
  prop("demuxer-max-back-bytes", cache == 0 ? "8MiB" : cache == 1 ? "16MiB" : "50MiB");
  prop("mute", ehResume ? "yes" : "no");
  prop("pause", "no");
  prop("sid", "no");   // the app picks the subtitle (video_escolher_legenda)
  // mpv's own video decoder (Hi10P, a video the TV refuses): 4 frame threads
  // on the 4 cores. 6 was tried (S95C 2026-12-08): fast motion got better but
  // normal scenes dropped frames. The two extra pictures in flight push the
  // TV's free memory lower, the kernel then spends 1-3 cores reclaiming
  // (kernel "system" 193-279 % with 64-107 MB free) and the whole TV sits at
  // 350-399 % of 400. Memory, not threads, is the limit here.
  prop("vd-lavc-threads", "4");
  // No direct rendering: with it mpv's decoder asks this app's drawing thread
  // for every picture's buffer, and that thread answers only while the video
  // is on screen. Hi10P hung on its first picture during the load and froze
  // the TV on exit (S95C 2026-12-08). This GPU has no 16-bit textures, so
  // 10-bit pictures are converted on the CPU anyway: nothing is lost.
  prop("vd-lavc-dr", "no");
  // Hi10P on these four cores (S95C 2026-12-08: all four at 95-100 %, picture
  // lagging). Only mpv's own decoder reads these; the TV-decoded paths do not:
  //  - no deblocking on pictures nothing else is built from (about 10-20 % of
  //    H.264 decode time, a little softness on those pictures only);
  //  - a late picture is skipped in the decoder instead of stalling.
  prop("vd-lavc-skiploopfilter", "nonref");
  prop("framedrop", "decoder+vo");
  // The read-ahead cap set for mpv's own decoding (VIDEO_RECONFIG) is undone:
  // 10 h, past what the byte limit above holds.
  prop("cache-secs", "36000");
  // mpv draws the video: keyframe seeks only. The TV hands pictures back only
  // once it is ready, which needs mpv's audio, which waits for a picture at
  // or after the seek point: mpv's stand-in picture is at the keyframe.
  prop("hr-seek", ajustes_mpv_video_gl() ? "no" : "default");
  startHdrTv();
  {
    /* Whenever mpv draws the video (mpv video output = mpv draws, or a video
     * the TV refuses, Hi10P): the cheapest GL path on a TV GPU, one bilinear
     * pass, no deband/linear-light passes. No dither and 8-bit working
     * buffers (rgba8, not rgba16f): Hi10P drawn by mpv lost 4-5 of every 24
     * pictures at drawing time (S95C 2026-12-08); a little more banding in
     * dark gradients is the cost. On the TV's video plane none of this runs
     * (no GL filtering there). */
    static const char *const leve[][2] = {
      { "scale", "bilinear" }, { "dscale", "bilinear" }, { "cscale", "bilinear" },
      { "dither-depth", "no" }, { "fbo-format", "rgba8" }, { "deband", "no" }, { "correct-downscaling", "no" },
      { "linear-downscaling", "no" }, { "sigmoid-upscaling", "no" }, { "hdr-compute-peak", "no" },
    };
    for (size_t i = 0; i < sizeof leve / sizeof leve[0]; i++) prop(leve[i][0], leve[i][1]);
  }
  {
    char inicio[32] = "none";
    int ms = ehResume ? resMs : iniPend ? iniMs : 0;
    if (ms > 0) snprintf(inicio, sizeof inicio, "%.3f", ms / 1000.0);
    else if (!ehResume && iniPend && iniPct > 0) snprintf(inicio, sizeof inicio, "%.4f%%", iniPct);   // mpv's own percent start
    prop("start", inicio);
  }
  { const char *u = url ? url : "";
    const char *q = strpbrk(u, "?#");
    snprintf(urlLog, sizeof urlLog, "%.*s%s", (int)(q ? (size_t)(q - u) : strlen(u)) > 120 ? 120 : (int)(q ? (size_t)(q - u) : strlen(u)), u, q ? "?..." : ""); }
  printf("[mpv] open %s | settings: audio %s, cache %s, HDR10 info %s (not built yet), HDR10+ from Dolby Vision %s, Hi10P deblocking %s, display bind %s, submit lock %s, struct check %s, frame probe %s, video %s, subtitles %s, ASS mode %d, window %s, %zu header bytes%s%s\n",
         urlLog, ajustes_mpv_audio() ? "Surround (lossless PCM)" : "Stereo",
         cache == 0 ? "Small 32/8 MiB" : cache == 1 ? "Medium 64/16 MiB" : "mpv default (150/50)",
         ajustes_mpv_hdr10() ? "On" : "Off", ajustes_mpv_hdr10p() ? "On (probe)" : "Off", ajustes_mpv_deblock() ? "On" : "Off",
         ajustes_mpv_bind_mpv() ? "mpv thread" : "main thread",
         ajustes_mpv_serial() ? "On" : "Off", ajustes_mpv_tamanho() ? "On" : "Off",
         ajustes_mpv_probe() == 1 ? "Frames + picture" : ajustes_mpv_probe() == 2 ? "Frames, no picture" : "Off",
         !ajustes_mpv_video_gl() ? "TV video plane" : ajustes_mpv_glbuf() == 1 ? "mpv draws (TV copies)" : ajustes_mpv_glbuf() == 2 ? "mpv draws (TV scales)" : "mpv draws (TV's own buffers)",
         assperf_get(AP_ESCALA) == AP_RES_TOTAL ? "Full (as mpvNova)" : "Optimized (soft pass 50 %)", assperf_get(AP_MPVASS),
         mpvJanelaNome(), usado, iniPend ? " start-at-point" : "", ehResume ? " resume" : "");
  fflush(stdout);
  abriuEmMs = (unsigned)(agoraNs() / 1000000LL);
  bindNoPrincipal();
  etapa("begin mpv-prepare");
  cmd("loadfile", url, "replace", NULL);
}
static void mParar(void) {
  if (!mpv) return;
  logMpv("stop");
  cmd("stop", NULL, NULL, NULL);
  atomic_store(&tocandoA, 0);
  prontoEnviado = tocandoEnviado = 0;
  atomic_store(&temLegenda, 0);
}
static void mPausar(int p) {
  if (!mpv) return;
  prop("pause", p ? "yes" : "no");
  if (p) nv_tpk_video_evento(EV_PAUSADO, 1, 0);
}
static void mBuscar(int ms) {
  char s[32];
  if (!mpv) return;
  snprintf(s, sizeof s, "%.3f", ms / 1000.0);
  buscaAlvoMs = ms;
  cmd("seek", s, "absolute+keyframes", NULL);
}
static void mVolume(int v) {
  char s[16];
  if (!mpv) return;
  snprintf(s, sizeof s, "%d", v < 0 ? 0 : v > 100 ? 100 : v);
  prop("volume", s);
}
static void mJanela(int x, int y, int w, int h) {
  char b[32];
  if (!mpv || w <= 0 || h <= 0) return;
  // The video rect inside the window: mpv's margins (it places the plane itself).
  snprintf(b, sizeof b, "%.4f", (double)x / telaW); prop("video-margin-ratio-left", b);
  snprintf(b, sizeof b, "%.4f", 1.0 - (double)(x + w) / telaW); prop("video-margin-ratio-right", b);
  snprintf(b, sizeof b, "%.4f", (double)y / telaH); prop("video-margin-ratio-top", b);
  snprintf(b, sizeof b, "%.4f", 1.0 - (double)(y + h) / telaH); prop("video-margin-ratio-bottom", b);
  printf("[mpv] video rect %d,%d %dx%d\n", x, y, w, h); fflush(stdout);
}
static void mAspecto(int x, int y, int w, int h, int lx, int ly, int lw, int lh) {
  (void)lx; (void)ly; (void)lw; (void)lh;
  mJanela(x, y, w, h);
}
static int mPos(void) { return atomic_load(&posMs); }
// 0 audio idx, 1 subtitle idx (-1 none), 2 subtitle offset ms, 3 speed %, 4 exact seek ms, 5 mute, 6 audio log.
static void mEscolher(int tipo, int idx) {
  char s[32];
  if (!mpv) return;
  switch (tipo) {
    case 0: snprintf(s, sizeof s, "%d", idx + 1); prop("aid", s); break;
    case 1:
      if (idx < 0) { prop("sid", "no"); atomic_store(&temLegenda, 0); }
      else { snprintf(s, sizeof s, "%d", idx + 1); prop("sid", s); atomic_store(&temLegenda, 1); }
      break;
    case 2: atomic_store(&atrasoUlt, idx); subAtraso(); break;
    case 3: {
      int r;
      snprintf(s, sizeof s, "%.2f", (idx < 25 ? 25 : idx > 400 ? 400 : idx) / 100.0);
      r = M.set_property_string(mpv, "speed", s);
      nv_tpk_video_evento(EV_VELOCIDADE, idx, r >= 0);
      break;
    }
    case 4:
      snprintf(s, sizeof s, "%.3f", idx / 1000.0); buscaAlvoMs = idx;
      // mpv draws the video: keyframe seeks only (see hr-seek in mAbrir).
      cmd("seek", s, ajustes_mpv_video_gl() ? "absolute+keyframes" : "absolute+exact", NULL);
      break;
    case 5: prop("mute", idx ? "yes" : "no"); break;
    case 6: diagnosticoAberto(); break;
    default: break;
  }
  printf("[mpv] choose %d/%d\n", tipo, idx); fflush(stdout);
}

// ---------------------------------------------------------------- swap
// video_tpk.c hands its host pointers here; video_mpv_trocar puts the right
// set back into its statics for each session.
static struct { FnAbrir abrir; FnSemArg parar; FnInt pausar, buscar, volume; FnRet janela; FnPos pos; FnEscolher escolher; FnAspecto aspecto; } host;
void video_mpv_host(void *abrir, void *parar, void *pausar, void *buscar, void *volume, void *janela, void *pos, void *escolher, void *aspecto) {
  host.abrir = (FnAbrir)abrir; host.parar = (FnSemArg)parar; host.pausar = (FnInt)pausar; host.buscar = (FnInt)buscar;
  host.volume = (FnInt)volume; host.janela = (FnRet)janela; host.pos = (FnPos)pos; host.escolher = (FnEscolher)escolher;
  host.aspecto = (FnAspecto)aspecto;
}
// Fills the caller's pointers with the engine for this session.
void video_mpv_ponteiros(int usarMpv, void **abrir, void **parar, void **pausar, void **buscar, void **volume,
                         void **janela, void **pos, void **escolher, void **aspecto) {
  static int anterior = -1;
  if (anterior == 1 && !usarMpv && mpv) mParar();             // leaving mpv: free the plane for Samsung's player
  if (anterior == 0 && usarMpv && host.parar) host.parar();  // and the other way round
  anterior = usarMpv;
  *abrir = usarMpv ? (void *)mAbrir : (void *)host.abrir;
  *parar = usarMpv ? (void *)mParar : (void *)host.parar;
  *pausar = usarMpv ? (void *)mPausar : (void *)host.pausar;
  *buscar = usarMpv ? (void *)mBuscar : (void *)host.buscar;
  *volume = usarMpv ? (void *)mVolume : (void *)host.volume;
  *janela = usarMpv ? (void *)mJanela : (void *)host.janela;
  *pos = usarMpv ? (void *)mPos : (void *)host.pos;
  *escolher = usarMpv ? (void *)mEscolher : (void *)host.escolher;
  *aspecto = usarMpv ? (void *)mAspecto : (void *)host.aspecto;
}
#endif
#endif
