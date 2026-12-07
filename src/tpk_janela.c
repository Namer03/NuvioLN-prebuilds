// OWN WAYLAND WINDOW for the Samsung .tpk (claude/mpv-tizen-PLAN.md, 2026-12-05).
//
// The NuvioTpk60 and NuvioTpk hosts of the mpv test branch (tizen-tpk/
// JanelaPropria.cs, NV_JANELA_PROPRIA) have no NUI. On the Ecore main thread
// the host calls nv_tpk_janela_criar(): this file opens ONE full-screen
// Ecore_Wl2 window (KhooLy's probe, fluxa native/tizen-esprobe), grabs the
// media keys, turns Ecore key events into the app's key path (nv_tpk_tecla)
// and gives the app thread the native EGL window (tpk.c makes the EGL context
// on it). Everything is dlopen'd: libnuvio.so gains no NEEDED, and the NUI
// hosts (NuvioTpk65) never call any of this.
//
// Window mode (Settings > "Window mode", file data/janela-modo.txt, written by
// ajustes.c): Opaque + video = ecore_wl2_window_alpha_set(0) + video_has(1)
// (plyn docs/tizen.md: hides Smart Hub under the hole on retail Tizen 9);
// Translucent = alpha_set(1). Opaque without video_has shows no video at all,
// so a missing video_has symbol falls back to Translucent.
//
// Also here: the main-thread runner (tpk_principal_rodar, for mpv's
// set_ecore_display and the keyboard) and the Samsung keyboard over Ecore IMF
// (replaces tizen-tpk/Voz.cs, which needs NUI): the same C bridge
// (nv_tpk_voz_registrar*, nv_tpk_texto_*), plyn's sequence.
#ifdef NV_TPK
#include <dlfcn.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/syscall.h>

void nv_tpk40_etapa(const char *linha);
void tpk_etapas_definir(const char *dados);
void nv_tpk_tecla(const char *nome, int apertou);
void tpk_janela_visivel(int visivel, const char *porque);
// entrada_texto.c (the release host's keyboard bridge, now called from C)
typedef void (*FnVoz)(void);
typedef void (*FnVozTextoTipo)(const char *atual, int tipo);
void nv_tpk_voz_registrar(FnVoz iniciar, FnVoz parar, int microfone);
void nv_tpk_voz_registrar_texto_tipo(FnVozTextoTipo abrir);
void nv_tpk_texto_valor(const char *v);
void nv_tpk_texto_cursor(int pos);
void nv_tpk_texto_fim(int confirmou);

static void etapa(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
#include <stdarg.h>
static void etapa(const char *fmt, ...) {
  char b[600];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(b, sizeof b, fmt, ap);
  va_end(ap);
  nv_tpk40_etapa(b);
}
static unsigned long fioId(void) { return (unsigned long)syscall(SYS_gettid); }

// ---------------------------------------------------------------- symbols
typedef unsigned char Eina_Bool;
typedef Eina_Bool (*EcoreEvCb)(void *data, int type, void *event);
static struct {
  int  (*wl2_init)(void);
  void*(*display_connect)(const char *);
  void*(*display_get)(void *);              // -> struct wl_display *
  void (*screen_size_get)(void *, int *, int *);
  void*(*window_new)(void *, void *, int, int, int, int);
  void (*window_show)(void *);
  void (*window_alpha_set)(void *, Eina_Bool);
  Eina_Bool (*window_alpha_get)(void *);
  void (*window_video_has)(void *, Eina_Bool);
  int  (*window_id_get)(void *);
  void*(*window_surface_get)(void *);        // -> struct wl_surface *
  void (*window_geometry_get)(void *, int *, int *, int *, int *);
  Eina_Bool (*keygrab_set)(void *, const char *, int, int, int, int);
  void*(*egl_window_create)(void *, int, int);
  void*(*egl_window_native_get)(void *);
  void*(*wl_egl_window_create)(void *, int, int);
  void*(*event_handler_add)(int, EcoreEvCb, const void *);
  void (*thread_safe_call_async)(void (*)(void *), void *);
  int  *ev_key_down, *ev_key_up;
  int  *ev_iconify, *ev_visibility, *ev_activate, *ev_deactivate;
} E;

static void *abrir(const char *const *nomes) {
  void *h = NULL;
  for (int i = 0; nomes[i] && !h; i++) h = dlopen(nomes[i], RTLD_NOW | RTLD_GLOBAL);
  return h;
}

static int carregar(void) {
  static const char *const nWl2[] = { "libecore_wl2.so.1", "libecore_wl2.so", NULL };
  static const char *const nEcore[] = { "libecore.so.1", "libecore.so", NULL };
  static const char *const nInput[] = { "libecore_input.so.1", "libecore_input.so", NULL };
  static const char *const nWegl[] = { "libwayland-egl.so.1", "libwayland-egl.so", NULL };
  void *wl2 = abrir(nWl2), *ecore = abrir(nEcore), *input = abrir(nInput), *wegl = abrir(nWegl);
  etapa("note own-window libs wl2=%s ecore=%s ecore_input=%s wayland-egl=%s",
        wl2 ? "yes" : "NO", ecore ? "yes" : "NO", input ? "yes" : "NO", wegl ? "yes" : "no");
  if (!wl2 || !ecore || !input) return -1;
#define S(lib, c, n) *(void **)&E.c = dlsym(lib, n)
  S(wl2, wl2_init, "ecore_wl2_init");
  S(wl2, display_connect, "ecore_wl2_display_connect");
  S(wl2, display_get, "ecore_wl2_display_get");
  S(wl2, screen_size_get, "ecore_wl2_display_screen_size_get");
  S(wl2, window_new, "ecore_wl2_window_new");
  S(wl2, window_show, "ecore_wl2_window_show");
  S(wl2, window_alpha_set, "ecore_wl2_window_alpha_set");
  S(wl2, window_alpha_get, "ecore_wl2_window_alpha_get");
  S(wl2, window_video_has, "ecore_wl2_window_video_has");
  S(wl2, window_id_get, "ecore_wl2_window_id_get");
  S(wl2, window_surface_get, "ecore_wl2_window_surface_get");
  S(wl2, window_geometry_get, "ecore_wl2_window_geometry_get");
  S(wl2, keygrab_set, "ecore_wl2_window_keygrab_set");
  S(wl2, egl_window_create, "ecore_wl2_egl_window_create");
  S(wl2, egl_window_native_get, "ecore_wl2_egl_window_native_get");
  S(wl2, ev_iconify, "ECORE_WL2_EVENT_WINDOW_ICONIFY_STATE_CHANGE");
  S(wl2, ev_visibility, "ECORE_WL2_EVENT_WINDOW_VISIBILITY_CHANGE");
  S(wl2, ev_activate, "ECORE_WL2_EVENT_WINDOW_ACTIVATE");
  S(wl2, ev_deactivate, "ECORE_WL2_EVENT_WINDOW_DEACTIVATE");
  if (wegl) S(wegl, wl_egl_window_create, "wl_egl_window_create");
  S(ecore, event_handler_add, "ecore_event_handler_add");
  S(ecore, thread_safe_call_async, "ecore_main_loop_thread_safe_call_async");
  S(input, ev_key_down, "ECORE_EVENT_KEY_DOWN");
  S(input, ev_key_up, "ECORE_EVENT_KEY_UP");
#undef S
  etapa("note own-window symbols: video_has=%s egl_window=%s/%s wl_egl=%s keygrab=%s iconify_ev=%s visibility_ev=%s",
        E.window_video_has ? "yes" : "NO", E.egl_window_create ? "yes" : "no", E.egl_window_native_get ? "yes" : "no",
        E.wl_egl_window_create ? "yes" : "no", E.keygrab_set ? "yes" : "no",
        E.ev_iconify ? "yes" : "no", E.ev_visibility ? "yes" : "no");
  if (!E.wl2_init || !E.display_connect || !E.display_get || !E.window_new || !E.window_show ||
      !E.window_alpha_set || !E.window_surface_get || !E.event_handler_add || !E.thread_safe_call_async ||
      !E.ev_key_down || !E.ev_key_up)
    return -2;
  if (!(E.egl_window_create && E.egl_window_native_get) && !E.wl_egl_window_create) return -3;
  return 0;
}

// ---------------------------------------------------------------- state
static void *janela, *wlDisplay, *eglNativo;
static int janW = 1920, janH = 1080, modoUsado = -1;   // 0 opaque+video, 1 translucent
static int iniciada;
static pthread_t fioPrincipal;

int tpk_janela_propria(void) { return iniciada; }
void *tpk_janela_ptr(void) { return janela; }
void *tpk_janela_wl_display(void) { return wlDisplay; }
void *tpk_janela_egl_nativo(void) { return eglNativo; }
void tpk_janela_tamanho(int *w, int *h) { if (w) *w = janW; if (h) *h = janH; }
const char *tpk_janela_modo_nome(void) {
  return modoUsado == 0 ? "opaque+video" : modoUsado == 1 ? "translucent" : "none";
}

// ---------------------------------------------------------------- runner
// Runs fn(arg) on the Ecore main thread and waits up to timeoutMs. A timed-out
// job is cancelled: if the main loop gets to it later it does nothing (the
// caller's arg may be gone). Returns 0 ran, 1 timed out, -1 no runner.
typedef struct {
  void (*fn)(void *);
  void *arg;
  int feito, cancelado, refs;
  pthread_mutex_t m;
  pthread_cond_t c;
} Tarefa;
static void tarefaSoltar(Tarefa *t) {
  int fim;
  pthread_mutex_lock(&t->m);
  fim = --t->refs == 0;
  pthread_mutex_unlock(&t->m);
  if (fim) { pthread_mutex_destroy(&t->m); pthread_cond_destroy(&t->c); free(t); }
}
static void tarefaRodar(void *p) {
  Tarefa *t = p;
  int cancel;
  pthread_mutex_lock(&t->m);
  cancel = t->cancelado;
  pthread_mutex_unlock(&t->m);
  if (!cancel) t->fn(t->arg);
  pthread_mutex_lock(&t->m);
  t->feito = 1;
  pthread_cond_broadcast(&t->c);
  pthread_mutex_unlock(&t->m);
  tarefaSoltar(t);
}
__attribute__((visibility("default")))
int tpk_principal_rodar(void (*fn)(void *), void *arg, int timeoutMs) {
  Tarefa *t;
  struct timespec ate;
  int r = 0;
  if (!fn) return -1;
  if (iniciada && pthread_equal(pthread_self(), fioPrincipal)) { fn(arg); return 0; }
  if (!E.thread_safe_call_async) {
    // NUI host (no own window): NUI's main thread runs the Ecore main loop too,
    // and libecore is already loaded by the framework.
    void *ec = dlopen("libecore.so.1", RTLD_NOW | RTLD_NOLOAD);
    if (!ec) ec = dlopen("libecore.so", RTLD_NOW | RTLD_NOLOAD);
    if (ec) *(void **)&E.thread_safe_call_async = dlsym(ec, "ecore_main_loop_thread_safe_call_async");
    printf("[janela] main-thread runner: ecore_main_loop_thread_safe_call_async %s (NUI host)\n",
           E.thread_safe_call_async ? "found" : "NOT found");
    fflush(stdout);
  }
  if (!E.thread_safe_call_async) return -1;
  t = calloc(1, sizeof *t);
  if (!t) return -1;
  t->fn = fn; t->arg = arg; t->refs = 2;
  pthread_mutex_init(&t->m, NULL);
  pthread_cond_init(&t->c, NULL);
  E.thread_safe_call_async(tarefaRodar, t);
  clock_gettime(CLOCK_REALTIME, &ate);
  ate.tv_sec += timeoutMs / 1000;
  ate.tv_nsec += (long)(timeoutMs % 1000) * 1000000L;
  if (ate.tv_nsec >= 1000000000L) { ate.tv_sec++; ate.tv_nsec -= 1000000000L; }
  pthread_mutex_lock(&t->m);
  while (!t->feito)
    if (pthread_cond_timedwait(&t->c, &t->m, &ate) != 0) { if (!t->feito) { t->cancelado = 1; r = 1; } break; }
  pthread_mutex_unlock(&t->m);
  if (r) { printf("[janela] main-thread runner: no answer in %d ms, call cancelled\n", timeoutMs); fflush(stdout); }
  tarefaSoltar(t);
  return r;
}
// Fire-and-forget (keyboard callbacks from the app thread).
static void principalPostar(void (*fn)(void *), void *arg) {
  if (iniciada && pthread_equal(pthread_self(), fioPrincipal)) { fn(arg); return; }
  if (E.thread_safe_call_async) E.thread_safe_call_async(fn, arg);
}

// ---------------------------------------------------------------- keys
// Ecore_Event_Key: keyname is the first member (Ecore_Input.h, every Tizen).
typedef struct { const char *keyname; const char *key; const char *string; const char *compose; } TeclaEv;
int tpk_imf_tecla(const char *nome, int apertou);
static int primeiraTecla;
static Eina_Bool teclaCb(void *data, int type, void *event) {
  const TeclaEv *k = event;
  int down = (int)(intptr_t)data;
  (void)type;
  if (!k || !k->keyname) return 1;
  if (down && !primeiraTecla) { primeiraTecla = 1; etapa("ok first-key %s via ecore", k->keyname); }
  if (tpk_imf_tecla(k->keyname, down)) return 1;
  nv_tpk_tecla(k->keyname, down);
  return 1;   // ECORE_CALLBACK_PASS_ON
}
typedef struct { unsigned int win; unsigned int iconified; unsigned int force; } IconEv;
typedef struct { unsigned int win; int fully_obscured; } VisEv;
static Eina_Bool iconCb(void *d, int t, void *ev) {
  const IconEv *e = ev; (void)d; (void)t;
  if (!e) return 1;
  etapa("note window iconified=%u force=%u", e->iconified, e->force);
  printf("[janela] iconified=%u force=%u\n", e->iconified, e->force); fflush(stdout);
  tpk_janela_visivel(!e->iconified, "iconify");
  return 1;
}
static Eina_Bool visCb(void *d, int t, void *ev) {
  const VisEv *e = ev; (void)d; (void)t;
  if (!e) return 1;
  etapa("note window fully_obscured=%d", e->fully_obscured);
  printf("[janela] fully_obscured=%d\n", e->fully_obscured); fflush(stdout);
  return 1;
}
static Eina_Bool focoCb(void *d, int t, void *ev) {
  (void)t; (void)ev;
  etapa("note window %s", d ? "activated" : "deactivated");
  return 1;
}

// Transport keys (plyn / flutter-tizen BindKeys), the list Program.cs grabs.
static const char *const teclasMidia[] = {
  "XF86AudioPlay", "XF86AudioPause", "XF86AudioPlayPause", "XF86PlayBack",
  "XF86AudioStop", "XF86AudioRewind", "XF86AudioForward",
  "XF86AudioNext", "XF86AudioPrev", "XF86NextChapter", "XF86PreviousChapter",
  "XF86RaiseChannel", "XF86LowerChannel", "XF86ChannelGuide", "XF86ChannelList", NULL };
static void reservaTeclas(void) {
  char ok[700] = "", nao[400] = "";
  if (!E.keygrab_set) { etapa("note keygrab unavailable"); return; }
  for (int i = 0; teclasMidia[i]; i++) {
    char *d = E.keygrab_set(janela, teclasMidia[i], 0, 0, 0, 2 /*TOPMOST*/) ? ok : nao;
    size_t n = strlen(d), cap = d == ok ? sizeof ok : sizeof nao;
    snprintf(d + n, cap - n, "%s%s", n ? " " : "", teclasMidia[i]);
  }
  etapa("ok keygrab topmost; refused [%s]", nao);
  printf("[janela] media keys grabbed TOPMOST: %s | refused: [%s]\n", ok, nao); fflush(stdout);
}

// Settings > Window mode, written by ajustes.c (read before the app runs).
static int lerModo(const char *dados) {
  char arq[600], b[32] = "";
  FILE *f;
  snprintf(arq, sizeof arq, "%s/janela-modo.txt", dados ? dados : ".");
  f = fopen(arq, "r");
  if (!f) return 0;
  if (!fgets(b, sizeof b, f)) b[0] = 0;
  fclose(f);
  return !strncmp(b, "translucent", 11) ? 1 : 0;
}

// Host, Ecore main thread, before nv_tpk_iniciar. 0 = window up.
__attribute__((visibility("default")))
int nv_tpk_janela_criar(const char *dados) {
  void *disp, *ew = NULL;
  int r, modo, sw = 0, sh = 0;
  if (iniciada) return 0;
  tpk_etapas_definir(dados);
  fioPrincipal = pthread_self();
  etapa("begin own-window (main thread tid %lu)", fioId());
  if ((r = carregar()) != 0) { etapa("fail own-window-libs %d", r); return -1; }
  r = E.wl2_init();
  etapa("%s wl-init -> %d", r > 0 ? "ok" : "fail", r);
  if (r <= 0) return -1;
  disp = E.display_connect(NULL);
  etapa("%s display-connect -> %p", disp ? "ok" : "fail", disp);
  if (!disp) return -1;
  wlDisplay = E.display_get(disp);
  if (E.screen_size_get) E.screen_size_get(disp, &sw, &sh);
  etapa("note screen-size %dx%d wl_display=%p", sw, sh, wlDisplay);
  if (sw >= 640 && sh >= 360) { janW = sw; janH = sh; }
  janela = E.window_new(disp, NULL, 0, 0, janW, janH);
  etapa("%s window-new %dx%d -> %p", janela ? "ok" : "fail", janW, janH, janela);
  if (!janela) return -1;
  modo = lerModo(dados);
  if (modo == 0 && !E.window_video_has) {
    etapa("note window-mode opaque+video asked but ecore_wl2_window_video_has is missing: translucent");
    modo = 1;
  }
  E.window_alpha_set(janela, modo == 0 ? 0 : 1);
  modoUsado = modo;
  etapa("ok window-mode %s (alpha_set %d, alpha_get %d)", tpk_janela_modo_nome(), modo == 0 ? 0 : 1,
        E.window_alpha_get ? (int)E.window_alpha_get(janela) : -1);
  E.window_show(janela);
  etapa("ok window-show id=%d", E.window_id_get ? E.window_id_get(janela) : -1);
  reservaTeclas();
  if (E.egl_window_create && E.egl_window_native_get) {
    ew = E.egl_window_create(janela, janW, janH);
    eglNativo = ew ? E.egl_window_native_get(ew) : NULL;
    etapa("%s egl-window ecore_wl2_egl_window -> %p native %p", eglNativo ? "ok" : "note", ew, eglNativo);
  }
  if (!eglNativo && E.wl_egl_window_create) {
    void *surf = E.window_surface_get(janela);
    eglNativo = surf ? E.wl_egl_window_create(surf, janW, janH) : NULL;
    etapa("%s egl-window wl_egl_window_create(surface %p) -> %p", eglNativo ? "ok" : "fail", surf, eglNativo);
  }
  if (!eglNativo) return -1;
  // plyn: video_has after the surface exists; opaque only.
  if (modo == 0) { E.window_video_has(janela, 1); etapa("ok video-has 1"); }
  E.event_handler_add(*E.ev_key_down, teclaCb, (void *)(intptr_t)1);
  E.event_handler_add(*E.ev_key_up, teclaCb, (void *)(intptr_t)0);
  if (E.ev_iconify) E.event_handler_add(*E.ev_iconify, iconCb, NULL);
  if (E.ev_visibility) E.event_handler_add(*E.ev_visibility, visCb, NULL);
  if (E.ev_activate) E.event_handler_add(*E.ev_activate, focoCb, (void *)1);
  if (E.ev_deactivate) E.event_handler_add(*E.ev_deactivate, focoCb, NULL);
  etapa("ok key-handlers");
  iniciada = 1;
  etapa("ok own-window %dx%d mode %s", janW, janH, tpk_janela_modo_nome());
  return 0;
}

// Host: the window the Samsung player binds to (player_set_ecore_wl_display).
__attribute__((visibility("default")))
void *nv_tpk_janela_ecore(void) { return janela; }
__attribute__((visibility("default")))
int nv_tpk_janela_largura(void) { return janW; }
__attribute__((visibility("default")))
int nv_tpk_janela_altura(void) { return janH; }

// =================================================================== IMF
// The Samsung keyboard (typing with Keyboard = System, and the search mic
// button), over Ecore IMF. Every IMF call is on the main thread. The text is
// kept here (the panel sends COMMIT strings, BackSpace keys and
// DELETE_SURROUNDING), then sent whole to the C bridge, as Voz.cs did.
typedef struct { void *ctx; int offset; int n_chars; } ImfApagar;
static struct {
  void *(*default_id_get)(void);   // returns const char *
  void *(*context_add)(const char *);
  void  (*client_window_set)(void *, void *);
  void  (*focus_in)(void *);
  void  (*focus_out)(void *);
  void  (*panel_show)(void *);
  void  (*panel_hide)(void *);
  void  (*layout_set)(void *, int);
  void  (*prediction_set)(void *, Eina_Bool);
  void  (*event_cb_add)(void *, int, void (*)(void *, void *, void *), const void *);
  void  (*panel_event_cb_add)(void *, int, void (*)(void *, void *, int), void *);
  void  (*surrounding_cb_set)(void *, Eina_Bool (*)(void *, void *, char **, int *), const void *);
  void  (*cursor_set)(void *, int);
  void  (*reset)(void *);
  int   (*init)(void);
} I;
static void *imfCtx;
static int imfCarregou;     // 0 not tried, 1 ok, -1 failed
static volatile int imfAberto;
static int imfViuPainel, imfModoTexto, imfTipo;
static char imfTexto[4096];
static int imfCursor;       // in characters
static unsigned imfSessao;
static int micEstado = -1;

static int u8len(const char *s, int bytes) {   // characters in the first `bytes`
  int n = 0;
  for (int i = 0; i < bytes && s[i]; i++) if (((unsigned char)s[i] & 0xC0) != 0x80) n++;
  return n;
}
static int u8off(const char *s, int chars) {   // byte offset of character `chars`
  int i = 0, n = 0;
  while (s[i]) {
    if (((unsigned char)s[i] & 0xC0) != 0x80) { if (n == chars) return i; n++; }
    i++;
  }
  return i;
}
static void imfEnviar(void) {
  nv_tpk_texto_valor(imfTexto);
  if (imfModoTexto) nv_tpk_texto_cursor(imfCursor);
}
static void imfCommit(void *d, void *ctx, void *ev) {
  const char *s = ev;
  size_t n, len, off;
  (void)d; (void)ctx;
  if (!imfAberto || !s) return;
  n = strlen(s); len = strlen(imfTexto); off = (size_t)u8off(imfTexto, imfCursor);
  if (len + n >= sizeof imfTexto) return;
  memmove(imfTexto + off + n, imfTexto + off, len - off + 1);
  memcpy(imfTexto + off, s, n);
  imfCursor += u8len(s, (int)n);
  printf("[texto] imf commit (%u bytes)\n", (unsigned)n); fflush(stdout);   // never the text
  imfEnviar();
}
static void imfApagarAntes(int nChars) {
  int fim = u8off(imfTexto, imfCursor), ini = u8off(imfTexto, imfCursor - nChars < 0 ? 0 : imfCursor - nChars);
  if (fim <= ini) return;
  memmove(imfTexto + ini, imfTexto + fim, strlen(imfTexto + fim) + 1);
  imfCursor = u8len(imfTexto, ini);
  imfEnviar();
}
static void imfDelSurround(void *d, void *ctx, void *ev) {
  const ImfApagar *a = ev;
  (void)d; (void)ctx;
  if (!imfAberto || !a) return;
  printf("[texto] imf delete_surrounding offset=%d n=%d\n", a->offset, a->n_chars); fflush(stdout);
  if (a->offset < 0) imfApagarAntes(-a->offset < a->n_chars ? -a->offset : a->n_chars);
}
static Eina_Bool imfRodeio(void *d, void *ctx, char **texto, int *cursor) {
  (void)d; (void)ctx;
  if (texto) *texto = strdup(imfTipo == 2 ? "" : imfTexto);
  if (cursor) *cursor = imfTipo == 2 ? 0 : imfCursor;
  return 1;
}
static void imfFechar(int resultado);
static void imfPainel(void *d, void *ctx, int valor) {
  (void)d; (void)ctx;
  // ECORE_IMF_INPUT_PANEL_STATE_SHOW 0, HIDE 1, WILL_SHOW 2
  printf("[texto] imf panel state %s\n", valor == 0 ? "Show" : valor == 1 ? "Hide" : "WillShow"); fflush(stdout);
  if (!imfAberto) return;
  if (valor == 0) imfViuPainel = 1;
  else if (valor == 1 && imfViuPainel) imfFechar(1);   // closed on the panel: what was said counts
}
static int imfCarregar(void) {
  static const char *const nomes[] = { "libecore_imf.so.1", "libecore_imf.so", NULL };
  void *h;
  if (imfCarregou) return imfCarregou > 0;
  imfCarregou = -1;
  h = abrir(nomes);
  if (!h) { printf("[texto] imf: libecore_imf not found\n"); fflush(stdout); return 0; }
#define S(c, n) *(void **)&I.c = dlsym(h, n)
  S(init, "ecore_imf_init"); S(default_id_get, "ecore_imf_context_default_id_get");
  S(context_add, "ecore_imf_context_add"); S(client_window_set, "ecore_imf_context_client_window_set");
  S(focus_in, "ecore_imf_context_focus_in"); S(focus_out, "ecore_imf_context_focus_out");
  S(panel_show, "ecore_imf_context_input_panel_show"); S(panel_hide, "ecore_imf_context_input_panel_hide");
  S(layout_set, "ecore_imf_context_input_panel_layout_set");
  S(prediction_set, "ecore_imf_context_prediction_allow_set");
  S(event_cb_add, "ecore_imf_context_event_callback_add");
  S(panel_event_cb_add, "ecore_imf_context_input_panel_event_callback_add");
  S(surrounding_cb_set, "ecore_imf_context_retrieve_surrounding_callback_set");
  S(cursor_set, "ecore_imf_context_cursor_position_set");
  S(reset, "ecore_imf_context_reset");
#undef S
  if (!I.init || !I.default_id_get || !I.context_add || !I.client_window_set || !I.focus_in ||
      !I.panel_show || !I.panel_hide || !I.event_cb_add || !I.panel_event_cb_add) {
    printf("[texto] imf: symbols missing\n"); fflush(stdout); return 0;
  }
  I.init();
  {
    const char *id = I.default_id_get();
    imfCtx = id ? I.context_add(id) : NULL;
    printf("[texto] imf: default id %s, context %p\n", id ? id : "(none)", imfCtx); fflush(stdout);
  }
  if (!imfCtx) return 0;
  I.client_window_set(imfCtx, (void *)(intptr_t)(E.window_id_get ? E.window_id_get(janela) : 0));
  I.event_cb_add(imfCtx, 3 /*COMMIT*/, imfCommit, NULL);
  I.event_cb_add(imfCtx, 4 /*DELETE_SURROUNDING*/, imfDelSurround, NULL);
  I.panel_event_cb_add(imfCtx, 0 /*STATE_EVENT*/, imfPainel, NULL);
  if (I.surrounding_cb_set) I.surrounding_cb_set(imfCtx, imfRodeio, NULL);
  imfCarregou = 1;
  return 1;
}
static void imfEsconder(void) {
  if (!imfCtx) return;
  I.panel_hide(imfCtx);
  if (I.focus_out) I.focus_out(imfCtx);
  if (I.reset) I.reset(imfCtx);
}
// resultado: 1 confirmed, 0 cancelled, -1 failed to show. Main thread.
static void imfFechar(int resultado) {
  int entrega;
  if (!imfAberto) return;
  imfAberto = 0;
  if (!imfModoTexto) {   // mic: trimmed, only with text
    char *p = imfTexto, *e;
    while (*p == ' ') p++;
    memmove(imfTexto, p, strlen(p) + 1);
    e = imfTexto + strlen(imfTexto);
    while (e > imfTexto && e[-1] == ' ') *--e = 0;
  }
  entrega = resultado == 1 && (imfTexto[0] || imfModoTexto);
  if (entrega) nv_tpk_texto_valor(imfTexto);
  nv_tpk_texto_fim(resultado < 0 ? -1 : entrega ? 1 : 0);
  imfEsconder();
  if (imfTipo == 2) memset(imfTexto, 0, sizeof imfTexto);
}
static void imfFalhouPrincipal(void *p) { (void)p; imfFechar(-1); }
static void imfCancelarPrincipal(void *p) { (void)p; imfFechar(0); }
// 3 s without the panel: give up, the app keyboard takes over.
typedef struct { unsigned sessao; } Prazo;
static void *prazoFio(void *p) {
  unsigned s = ((Prazo *)p)->sessao;
  free(p);
  usleep(3000 * 1000);
  if (imfAberto && !imfViuPainel && s == imfSessao) {
    printf("[texto] keyboard startup failed: panel did not appear within 3 s\n"); fflush(stdout);
    principalPostar(imfFalhouPrincipal, NULL);
  }
  return NULL;
}
typedef struct { char *atual; int tipo, texto; } Abrir;
static void imfAbrirPrincipal(void *p) {
  Abrir *a = p;
  if (imfAberto) { free(a->atual); free(a); return; }
  if (!imfCarregar()) {
    int t = a->texto;
    free(a->atual); free(a);
    nv_tpk_texto_fim(t ? -1 : 0);
    return;
  }
  imfModoTexto = a->texto; imfTipo = a->tipo;
  snprintf(imfTexto, sizeof imfTexto, "%s", a->atual ? a->atual : "");
  imfCursor = u8len(imfTexto, (int)strlen(imfTexto));
  free(a->atual); free(a);
  // EMAIL 2, PASSWORD 11 (Ecore_IMF_Input_Panel_Layout); NORMAL 0
  if (I.layout_set) I.layout_set(imfCtx, imfTipo == 2 ? 11 : imfTipo == 1 ? 2 : 0);
  if (I.prediction_set) I.prediction_set(imfCtx, imfTipo != 2);
  if (I.cursor_set) I.cursor_set(imfCtx, imfCursor);
  imfAberto = 1; imfViuPainel = 0; imfSessao++;
  I.focus_in(imfCtx);
  I.panel_show(imfCtx);
  printf("[texto] imf: Samsung keyboard asked (%s, type %d)\n", imfModoTexto ? "typing" : "microphone", imfTipo);
  fflush(stdout);
  { pthread_t t; Prazo *pz = malloc(sizeof *pz);
    if (pz) { pz->sessao = imfSessao; if (pthread_create(&t, NULL, prazoFio, pz) == 0) pthread_detach(t); else free(pz); } }
}
static void imfPararPrincipal(void *p) {
  (void)p;
  if (!imfAberto) return;
  imfAberto = 0;   // the app closed it: hide without answering
  imfEsconder();
}
// C bridge callbacks (app thread) -> main thread.
static void cbIniciar(void) {
  Abrir *a = calloc(1, sizeof *a);
  if (!a) return;
  principalPostar(imfAbrirPrincipal, a);
}
static void cbParar(void) { principalPostar(imfPararPrincipal, NULL); }
static void cbAbrirTextoTipo(const char *atual, int tipo) {
  Abrir *a = calloc(1, sizeof *a);
  if (!a) return;
  a->atual = strdup(atual ? atual : "");
  a->tipo = tipo; a->texto = 1;
  principalPostar(imfAbrirPrincipal, a);
}
// Keys while the panel is up (main thread, before the app's key path).
// Most keys go to the panel itself; the ones that reach the window (plyn):
// BackSpace deletes, Select / Return is Done, Cancel / XF86Back cancels,
// Left / Right move the cursor. 1 = handled here.
int tpk_imf_tecla(const char *nome, int apertou) {
  if (!imfAberto || !nome) return 0;
  if (!apertou) return !strcmp(nome, "Left") || !strcmp(nome, "Right") || !strcmp(nome, "BackSpace");
  if (!strcmp(nome, "BackSpace")) { imfApagarAntes(1); return 1; }
  if (!strcmp(nome, "Select") || !strcmp(nome, "Return") || !strcmp(nome, "KP_Enter")) { imfFechar(1); return 1; }
  if (!strcmp(nome, "Cancel") || !strcmp(nome, "XF86Back") || !strcmp(nome, "Escape")) { imfFechar(0); return 1; }
  if (!strcmp(nome, "Left") || !strcmp(nome, "Right")) {
    int n = u8len(imfTexto, (int)strlen(imfTexto)), q = imfCursor + (nome[0] == 'L' ? -1 : 1);
    if (q < 0) q = 0;
    if (q > n) q = n;
    if (q != imfCursor) { imfCursor = q; if (I.cursor_set) I.cursor_set(imfCtx, q); if (imfModoTexto) nv_tpk_texto_cursor(q); }
    return 1;
  }
  return 0;
}
// Host OnPause / exit: cancel what is open.
__attribute__((visibility("default")))
void nv_tpk_teclado_cancelar(void) {
  if (imfAberto) principalPostar(imfCancelarPrincipal, NULL);
}

static int sistemaMicrofone(void) {
  int (*get)(const char *, unsigned char *);
  unsigned char v = 0;
  void *h = dlopen("libcapi-system-info.so.0", RTLD_NOW);
  if (!h) return -1;
  *(void **)&get = dlsym(h, "system_info_get_platform_bool");
  if (!get || get("http://tizen.org/feature/microphone", &v) != 0) return -1;
  return v ? 1 : 0;
}
// Host, after nv_tpk_iniciar: the keyboard bridge, as Voz.cs registered it.
__attribute__((visibility("default")))
void nv_tpk_teclado_registrar(void) {
  micEstado = sistemaMicrofone();
  nv_tpk_voz_registrar(cbIniciar, cbParar, micEstado);
  nv_tpk_voz_registrar_texto_tipo(cbAbrirTextoTipo);
  printf("[texto] own window: Samsung keyboard over Ecore IMF registered (microphone=%d)\n", micEstado);
  fflush(stdout);
}
#endif
