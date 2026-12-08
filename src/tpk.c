// Ponte do alvo .tpk da Samsung. Ver o porque em tpk.h.
//
// O mesmo protocolo serve aos dois hosts: no Tizen 6+ quem chama
// nv_tpk_quadro e o render do GLWindow (NUI); no 4/5 e o OnUpdate da
// TVGLApplication da Samsung (Tizen.NET.TV), o molde do JuvoPlayer.OpenGL.
// Nos dois o contexto esta corrente quando a chamada chega, e quem troca os
// buffers e o framework, depois que ela volta.
//
// Dois fios dividem UM contexto EGL, o do GLWindow do host .NET:
//   - o fio de desenho do NUI chama nv_tpk_quadro() com o contexto corrente,
//     solta o contexto, passa a vez ao app e espera ele devolver;
//   - o fio do app roda o main() de sempre; quando o laco chega no
//     SDL_GL_SwapWindow (tpk_gl_trocar) ele solta o contexto e devolve a vez.
// Quem troca os buffers e o GLWindow, depois que nv_tpk_quadro retorna. Um
// contexto EGL so pode estar corrente num fio por vez; a vez (`vez`) garante
// isso sem que nenhum dos lados precise saber o que o outro faz.
#ifdef NV_TPK
#include "tpkdesp.h"
#include "tpkteclas.h"
#include "layout.h"
#include <SDL2/SDL.h>
#include "tpk_egl.h"
#include <GLES2/gl2.h>
#include <time.h>
#include <dlfcn.h>
#include <pthread.h>
#include <stdio.h>
#include <locale.h>
#include "assrender.h"
#include "video.h"
#include "logrede.h"   // nv_tpk_log_net: logrede_limpar
#include "player.h"
#include "cdnlink.h"
#include "streams.h"
#include "tbburn.h"
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>

int main(int argc, char **argv);
int tpk_janela_propria(void);           // tpk_janela.c
void tpk_janela_tamanho(int *w, int *h);

// Shared startup trace: persist native steps for every TPK host.
// ---------------------------------------------------------------- RASTRO
// Ver tpk.h. Caminho definido em nv_tpk_iniciar (data/tpk-etapas.txt); o host
// .NET escreve no mesmo arquivo com O_APPEND, e cada linha e UM write, entao
// as duas fontes nao se misturam. Sem stdio: se o processo morrer logo depois,
// a linha ja esta no disco. Tambem vai para o nuvio.log (printf), que e o que
// o envio automatico sobe quando o login funcionar.
static char etapasArq[600], etapasAnt[600];
// The own-window host (tpk_janela.c) writes steps before nv_tpk_iniciar.
// Lifecycle trace (tpk_vida.c): every step also goes there, with the time.
void tpk_vida_iniciar(const char *dados);
void tpk_vida_evento(const char *fmt, ...);
void video_mpv_migalha(const char *onde);   // video_mpv_tpk.c: breadcrumbs of the first mpv frames
void tpk_etapas_definir(const char *dados) {
  if (etapasArq[0] || !dados) return;
  snprintf(etapasArq, sizeof etapasArq, "%s/tpk-etapas.txt", dados);
  snprintf(etapasAnt, sizeof etapasAnt, "%s/tpk-etapas-anterior.txt", dados);
}
void nv_tpk40_etapa(const char *linha) {
  char buf[700];
  int fd, n;
  if (!etapasArq[0] || !linha) return;
  n = snprintf(buf, sizeof buf, "native %s\n", linha);
  if (n <= 0) return;
  if ((size_t)n >= sizeof buf) n = (int)sizeof buf - 1;
  fd = open(etapasArq, O_WRONLY | O_CREAT | O_APPEND, 0644);
  if (fd >= 0) { (void)!write(fd, buf, (size_t)n); close(fd); }
  printf("[etapa] %s", buf);
  fflush(stdout);
  tpk_vida_evento("step %s", buf);
}
// O rastro do arranque ANTERIOR (renomeado pelo host) entra no nuvio.log desta
// execucao, para subir com o envio automatico. Chamado do fio do app depois
// que o main() ja redirecionou o stdout para o log.
static void etapasAnteriorParaLog(void) {
  static int feito;
  FILE *f;
  char l[400];
  if (feito || !etapasAnt[0]) return;
  feito = 1;
  f = fopen(etapasAnt, "r");
  if (!f) return;
  while (fgets(l, sizeof l, f)) printf("[etapa-anterior] %s", l);
  fclose(f);
  fflush(stdout);
}

static char erro[512];
TpkEgl tpkEgl;
int tpk_egl_carregar(void) {
  static const char *const nomes[] = { "libEGL.so.1", "libEGL.so", "libEGL.so.1.4", NULL };
  void *h = NULL;
  int i;
  for (i = 0; nomes[i] && !h; i++) h = dlopen(nomes[i], RTLD_NOW | RTLD_GLOBAL);
  if (!h) { snprintf(erro, sizeof erro, "libEGL not found: %s", dlerror()); return -1; }
#define PEGA(c, n) *(void **)&tpkEgl.c = dlsym(h, n)
  PEGA(GetCurrentDisplay, "eglGetCurrentDisplay"); PEGA(GetCurrentSurface, "eglGetCurrentSurface");
  PEGA(GetCurrentContext, "eglGetCurrentContext"); PEGA(GetError, "eglGetError");
  PEGA(QueryContext, "eglQueryContext"); PEGA(QuerySurface, "eglQuerySurface");
  PEGA(ChooseConfig, "eglChooseConfig");
  PEGA(GetConfigAttrib, "eglGetConfigAttrib"); PEGA(GetDisplay, "eglGetDisplay");
  PEGA(Initialize, "eglInitialize"); PEGA(BindAPI, "eglBindAPI");
  PEGA(CreateWindowSurface, "eglCreateWindowSurface"); PEGA(CreateContext, "eglCreateContext");
  PEGA(SwapInterval, "eglSwapInterval"); PEGA(SwapBuffers, "eglSwapBuffers");
  PEGA(MakeCurrent, "eglMakeCurrent"); PEGA(GetProcAddress, "eglGetProcAddress");
#undef PEGA
  // These calls are unconditional in the context handoff and GL diagnostics.
#define REQUIRED(c, n) if (!tpkEgl.c) { snprintf(erro, sizeof erro, "libEGL missing %s", n); return -1; }
  REQUIRED(GetCurrentDisplay, "eglGetCurrentDisplay");
  REQUIRED(GetCurrentSurface, "eglGetCurrentSurface");
  REQUIRED(GetCurrentContext, "eglGetCurrentContext");
  REQUIRED(MakeCurrent, "eglMakeCurrent");
  REQUIRED(GetError, "eglGetError");
  REQUIRED(QueryContext, "eglQueryContext");
  REQUIRED(ChooseConfig, "eglChooseConfig");
  REQUIRED(GetConfigAttrib, "eglGetConfigAttrib");
#undef REQUIRED
  erro[0] = 0;
  return 0;
}

// A VEZ. Quem tem a vez pode ter o contexto corrente; o outro nao toca em GL.
//   vez == VEZ_NUI: o fio do framework (render do GLWindow, ou o OnUpdate da
//                   TVGLApplication) segura o contexto;
//   vez == VEZ_APP: o fio do app esta desenhando um quadro.
// `pendente` = o app entregou um quadro que ainda nao foi trocado na tela.
// `appEsperando` = o app esta parado em tpk_gl_criar/tpk_gl_trocar esperando
// a vez; so entao vale a pena entregar o contexto.
enum { VEZ_NUI = 0, VEZ_APP = 1 };
static pthread_mutex_t trava = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t  mudou = PTHREAD_COND_INITIALIZER;
static int vez = VEZ_NUI, iniciado, terminou, pendente, appEsperando, nuiCorrente = 1;
static EGLDisplay dpy = EGL_NO_DISPLAY;
static EGLSurface sup = EGL_NO_SURFACE;
static EGLContext ctx = EGL_NO_CONTEXT;
static int telaW = 1920, telaH = 1080;
static int saidaPedida;
void tpk_pedir_saida(int w, int h) {
  // Menor que 1080 (o "720p leve") e pedido ao host tambem; sem suporte o
  // host devolve 1920 e o codigo interno em 720 cobre a diferenca.
  __atomic_store_n(&saidaPedida, w >= 3840 && h >= 2160 ? 3840 :
                                  w <= 1280 && h <= 720 ? 1280 : 1920,
                   __ATOMIC_RELEASE);
}
// Read by the host before constructing GLWindow; zero means startup is pending.
__attribute__((visibility("default")))
int nv_tpk_saida_pedida(void) { return __atomic_load_n(&saidaPedida, __ATOMIC_ACQUIRE); }
static char dirArte[512];
// Configuracao do host (nv_tpk_config): quanto o framework espera o app num
// quadro (ms; <0 = ate ele terminar) e se desliga o vsync do eglSwapBuffers.
static int esperaMs = 50, swapZero;
static unsigned nQuadros, nPulados;
static int contextoFalhou; // Render-thread only; do not poll the app thread's error buffer.

// Fio do app: devolve a vez ao framework e espera ela voltar.
static int cicloPendente;
static void appEsperaVez(int entregou) {
  pthread_mutex_lock(&trava);
  if (entregou) { vez = VEZ_NUI; pendente = 1; pthread_cond_broadcast(&mudou); }
  appEsperando = 1;
  pthread_cond_broadcast(&mudou);
  while (vez != VEZ_APP || cicloPendente) {
    if (cicloPendente) {
      Uint32 tipo = cicloPendente == 2 ? SDL_APP_LOWMEMORY : SDL_APP_WILLENTERBACKGROUND;
      cicloPendente = 0;
      pthread_mutex_unlock(&trava);
      player_ciclo_evento(tipo);
      pthread_mutex_lock(&trava);
      pthread_cond_broadcast(&mudou);
    } else pthread_cond_wait(&mudou, &trava);
  }
  appEsperando = 0;
  pthread_mutex_unlock(&trava);
}

static void *fioApp(void *arg) {
  char *argv[] = { "nuvio", dirArte, NULL };
  int r;
  (void)arg;
  nv_tpk40_etapa("note app-main started");
  r = main(2, argv);
  nv_tpk40_etapa("note app-main returned");
  printf("[tpk] main devolveu %d\n", r);
  fflush(stdout);
  pthread_mutex_lock(&trava);
  if (vez == VEZ_APP) eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
  terminou = 1;
  vez = VEZ_NUI;
  pthread_cond_broadcast(&mudou);
  pthread_mutex_unlock(&trava);
  return NULL;
}
// A source focused 1 s in the source list (streams.h): the early TorBox
// lookup for burn-in. tbburn_procurar_cedo checks the plan, the setting and
// the file kind; an MP4 source never has an embedded ASS track.
static void tpkFonteEmFoco(const Stream *s) {
  if (!s || s->mp4) return;
  tbburn_procurar_cedo(s->url, s->hashTorrent[0] ? s->hashTorrent : s->infoHash, s->arquivo, s->tamanhoBytes,
                       "source focused 1 s");
}


// Chamada uma vez pelo host, antes do primeiro quadro. Os caminhos vem do
// Tizen.Applications (res/ e data/ do pacote): no .tpk nao ha HOME util nem
// pasta ao lado do executavel.
__attribute__((visibility("default")))
int nv_tpk_iniciar(const char *arte, const char *dados, int w, int h) {
  pthread_t t;
  pthread_attr_t at;
  char log[600];
  if (iniciado) return 0;
  iniciado = 1;
  // O locale do host (.NET, idioma da TV) chega aqui ja aplicado; o main()
  // volta o numerico para o C, e isto cobre o que roda antes dele.
  setlocale(LC_NUMERIC, "C");
  tpk_etapas_definir(dados);
  nv_tpk40_etapa("begin egl-load");
  if (tpk_egl_carregar() != 0) { nv_tpk40_etapa(erro); nv_tpk40_etapa("fail egl-load"); return -1; }
  nv_tpk40_etapa("ok egl-load");
  if (w > 0 && h > 0) { telaW = w; telaH = h; }
  if (tpk_janela_propria()) tpk_janela_tamanho(&telaW, &telaH);
  snprintf(dirArte, sizeof dirArte, "%s", arte);
  // <pacote>/res/art: o motor P2P (p2pmotor_motor.c) acha a libnuvio_engine.so
  // em <pacote>/lib mesmo quando esta libnuvio.so e a encenada em data/.
  setenv("NUVIO_TPK_ARTE", arte, 1);
  snprintf(log, sizeof log, "%s/nuvio.log", dados);
  { char ant[600];
    snprintf(ant, sizeof ant, "%s/nuvio-anterior.log", dados);
    setenv("NUVIO_LOG_ANTERIOR", ant, 1); }
  setenv("NUVIO_DADOS", dados, 1);
  if (tpk_janela_propria()) tpk_vida_iniciar(dados);   // data/tpk-vida.txt (lifecycle trace)
  tpkdesp_iniciar(dados);   // saida pela TV != queda (tpkdesp.h)
  // LINK DO CDN (cdnlink.h): o player da TV recebe o endereco final no CDN; a
  // verificacao das fontes guarda o que ja resolveu.
  { static const CdnlinkGanchos g = { cdnlink_origem_ok, cdnlink_recente, cdnlink_resolver, cdnlink_validade_ms };
    video_tpk_cdn_ganchos(&g);
    stream_cdn_lembrar = cdnlink_lembrar;
    stream_cdn_resolvido = cdnlink_resolvido; }
  // TorBox burn-in (tbburn.h, owner 18/11): a source focused 1 s in the list is
  // looked up in the TorBox account early.
  stream_foco_demorado = tpkFonteEmFoco;
  setenv("NUVIO_LOG", log, 1);
  setenv("HOME", dados, 1);
  setenv("SDL_VIDEODRIVER", "dummy", 1);
  assrender_fios_ambiente();   // libass event threads = usable CPUs (1-core 4/5 sandbox)
  nv_tpk40_etapa("ok native-environment");
  pthread_attr_init(&at);
  // O main() e o laco usam pilha como um processo normal (buffers de 4-8 KB
  // aos montes); o padrao de fio do Tizen e 8 MB mas nao e garantido.
  pthread_attr_setstacksize(&at, 8 << 20);
  nv_tpk40_etapa("begin app-thread");
  int rc = pthread_create(&t, &at, fioApp, NULL);
  pthread_attr_destroy(&at);
  if (rc != 0) {
    snprintf(erro, sizeof erro, "pthread_create failed: %d", rc);
    nv_tpk40_etapa(erro); nv_tpk40_etapa("fail app-thread"); return -1;
  }
  nv_tpk40_etapa("ok app-thread");
  pthread_detach(t);
  return 0;
}

// Linha do host (.NET) no mesmo nuvio.log do app: e o log que o painel da TV
// (tecla vermelha) mostra e o que o envio automatico sobe.
__attribute__((visibility("default")))
void nv_tpk_log(const char *linha) {
  printf("[host] %s\n", linha ? linha : "");
  if (linha && strstr(linha, "[etapa]")) tpk_vida_evento("host %s", linha);
  tpkdesp_linha(linha);
  video_tpk_log_host(linha);
  fflush(stdout);
}

// Linha de erro do .NET (tizen-tpk/NetLog.cs) com o tempo de sessao, a mesma
// base dos registros de falha do queda.c ("t=" = SDL_GetTicks). A mensagem de
// uma excecao pode trazer URL com token, chave, senha ou cookie (a de rede
// traz a URL inteira): passa por logrede_limpar, as mesmas regras da pagina
// de log, ANTES de chegar ao log. Linha longa e cortada (o buffer e fixo e a
// limpeza so encurta).
__attribute__((visibility("default")))
void nv_tpk_log_net(const char *linha) {
  char b[1024];
  Uint32 t = SDL_GetTicks();
  snprintf(b, sizeof b, "%s", linha ? linha : "");
  logrede_limpar(b);
  printf("[net t=%u.%03us] %s\n", (unsigned)(t / 1000), (unsigned)(t % 1000), b);
  fflush(stdout);
}

// 1 depois que o main() do app devolveu: o host fecha.
__attribute__((visibility("default")))
int nv_tpk_terminou(void) { return terminou; }

// Motivo de o app nao ter subido, para o host por na tela ("" = nenhum).
__attribute__((visibility("default")))
const char *nv_tpk_erro(void) { return erro; }

// Host, antes do primeiro quadro. esperaMs: quanto cada quadro do framework
// espera o app (<0 = sem limite, para o GLWindow da API8, que troca os
// buffers mesmo quando o quadro e pulado). swapZero: eglSwapInterval(0) —
// no Tizen 9 o swap com intervalo 1 espera o vblank do TDM e o GLWindow ja
// dorme ate 60 Hz sozinho (dali-adaptor gl-window-render-thread.cpp).
__attribute__((visibility("default")))
void nv_tpk_config(int espera, int zero) { esperaMs = espera; swapZero = zero; }

// Fio do framework, contexto dele corrente (ou nao, se o app ficou com a vez
// no quadro anterior). Devolve 1 = troque os buffers, 0 = pule este quadro
// (nao houve desenho novo), -1 = o app acabou, feche.
//
// Nunca espera mais que esperaMs: no Tizen 6.0 este callback roda no fio
// PRINCIPAL do NUI (AddIdle, gl-window-impl.cpp da 6.0), e segurar aqui
// seguraria teclas, relogio e eventos do player. Se o app nao terminou o
// quadro a tempo, o contexto fica com ele e o quadro seguinte do framework
// pula ate ele devolver.
static int quadroInterno(void);
static double ritmoMs(void) {
  struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
  return ts.tv_sec * 1e3 + ts.tv_nsec / 1e6;
}
// [tpk-ritmo] (owner 08/12/2026: the overlay is not smooth on any screen;
// the app draws in 1-6 ms but waits 25-50 ms for its turn). Every 10 s: how
// often the host calls nv_tpk_quadro, how long the call stays with us (the
// app's turn), and how long the host takes between our return and its next
// call (its swap, its sleep, DALi). Splits "we are slow" from "the host is".
static struct {
  double t0, ultEntrada, ultSaida;
  unsigned n, troca, pula, faixa[4];
  double entreSoma, entrePior, dentroSoma, dentroPior, foraSoma, foraPior;
} ritmo;
__attribute__((visibility("default")))
int nv_tpk_quadro(void) {
  double e = ritmoMs(), s;
  int r;
  if (ritmo.ultEntrada > 0.0) {
    double entre = e - ritmo.ultEntrada, fora = e - ritmo.ultSaida;
    ritmo.n++;
    ritmo.entreSoma += entre; if (entre > ritmo.entrePior) ritmo.entrePior = entre;
    ritmo.foraSoma += fora; if (fora > ritmo.foraPior) ritmo.foraPior = fora;
    ritmo.faixa[entre < 18.0 ? 0 : entre < 25.0 ? 1 : entre < 35.0 ? 2 : 3]++;
  } else ritmo.t0 = e;
  r = quadroInterno();
  s = ritmoMs();
  if (ritmo.ultEntrada > 0.0) {
    double dentro = s - e;
    ritmo.dentroSoma += dentro; if (dentro > ritmo.dentroPior) ritmo.dentroPior = dentro;
    if (r == 1) ritmo.troca++; else if (r == 0) ritmo.pula++;
  }
  ritmo.ultEntrada = e; ritmo.ultSaida = s;
  if (ritmo.n >= 30 && s - ritmo.t0 >= 10000.0) {
    printf("[tpk-ritmo] 10s: %u host calls (%u swapped, %u skipped); between calls avg %.1f ms worst %.1f"
           " [<18 ms %u, 18-25 %u, 25-35 %u, >35 %u]; inside ours avg %.1f worst %.1f;"
           " host between our return and its next call avg %.1f worst %.1f\n",
           ritmo.n, ritmo.troca, ritmo.pula, ritmo.entreSoma / ritmo.n, ritmo.entrePior,
           ritmo.faixa[0], ritmo.faixa[1], ritmo.faixa[2], ritmo.faixa[3],
           ritmo.dentroSoma / ritmo.n, ritmo.dentroPior, ritmo.foraSoma / ritmo.n, ritmo.foraPior);
    fflush(stdout);
    memset(&ritmo, 0, sizeof ritmo);
    ritmo.t0 = s; ritmo.ultEntrada = e; ritmo.ultSaida = s;
  }
  return r;
}
static int quadroInterno(void) {
  int r;
  if (contextoFalhou) return -1;
  if (ctx == EGL_NO_CONTEXT) {
    dpy = eglGetCurrentDisplay();
    sup = eglGetCurrentSurface(EGL_DRAW);
    ctx = eglGetCurrentContext();
    if (dpy == EGL_NO_DISPLAY || sup == EGL_NO_SURFACE || ctx == EGL_NO_CONTEXT) {
      contextoFalhou = 1;
      snprintf(erro, sizeof erro, "No current EGL display/surface/context (error 0x%x)", eglGetError());
      nv_tpk40_etapa(erro); nv_tpk40_etapa("fail egl-context");
      return -1;
    }
    nv_tpk40_etapa("ok egl-context");
    if (swapZero && tpkEgl.SwapInterval) tpkEgl.SwapInterval(dpy, 0);
    printf("[tpk] contexto do framework: dpy=%p sup=%p ctx=%p espera=%d swap0=%d\n",
           dpy, sup, ctx, esperaMs, swapZero);
    // A linha do FURO: quantos bits de alfa o EGL entregou de fato nesta
    // janela. A=0 -> o chuvisco do furo nao tem como virar transparencia e o
    // plano de video nunca aparece (relato: "chuvisco" por cima do video na
    // Tizen 4.0). E o atalho para a pergunta "o host pediu alfa?".
    { EGLint id = 0;
      EGLConfig cfg;
      EGLint n = 0, pede[] = { EGL_CONFIG_ID, 0, EGL_NONE };
      eglQueryContext(dpy, ctx, EGL_CONFIG_ID, &id);
      pede[1] = id;
      if (eglChooseConfig(dpy, pede, &cfg, 1, &n) && n == 1) {
        EGLint R = -1, G = -1, B = -1, A = -1, surf = -1;
        eglGetConfigAttrib(dpy, cfg, EGL_RED_SIZE, &R);
        eglGetConfigAttrib(dpy, cfg, EGL_GREEN_SIZE, &G);
        eglGetConfigAttrib(dpy, cfg, EGL_BLUE_SIZE, &B);
        eglGetConfigAttrib(dpy, cfg, EGL_ALPHA_SIZE, &A);
        eglGetConfigAttrib(dpy, cfg, EGL_SURFACE_TYPE, &surf);
        printf("[tpk] egl config id=%d R%d G%d B%d A%d surf=0x%x%s\n",
               (int)id, (int)R, (int)G, (int)B, (int)A, (int)surf,
               A > 0 ? "" : "  <<< SEM ALFA: o furo nao revela o video");
      } else printf("[tpk] egl config id=%d nao encontrada pelo ChooseConfig\n", (int)id);
      { GLint ga = -1;
        glGetIntegerv(GL_ALPHA_BITS, &ga);
        printf("[tpk] framebuffer GL alpha bits=%d%s\n", (int)ga,
               ga > 0 ? "" : "  <<< drawable sem alfa"); }
      // O desenho do app cobre telaW x telaH (o que o host disse). Se a
      // superficie real e MAIOR, o resto fica com o que o buffer trouxer — o
      // "chuvisco" por cima do video da Tizen 4.0.
      if (tpkEgl.QuerySurface) {
        EGLint sw = 0, sh = 0;
        eglQuerySurface(dpy, sup, EGL_WIDTH, &sw);
        eglQuerySurface(dpy, sup, EGL_HEIGHT, &sh);
        printf("[tpk] superficie %dx%d (app desenha %dx%d)%s\n",
               (int)sw, (int)sh, telaW, telaH,
               (sw != telaW || sh != telaH) ? "  <<< TAMANHO ERRADO" : "");
        // O app ainda nao leu o tamanho (ele so ganha a vez depois deste
        // quadro): adota o da superficie. Sem isto, numa superficie maior o
        // app desenha so um canto e o resto mostra o que o buffer trouxe —
        // o "chuvisco" por cima do video da Tizen 4.0. O plano de video e
        // posicionado em pixels da superficie (video_escala_definir): errado
        // tambem fica o retangulo dele.
        // 1x1 = janela do host ainda sem tamanho no primeiro quadro (Tizen 9,
        // 2.0.7: tela preta, reabrir as vezes resolve). Fica o tamanho do host.
        if (sw >= 640 && sh >= 360 && ((int)sw != telaW || (int)sh != telaH)) {
          telaW = (int)sw; telaH = (int)sh;
          printf("[tpk] tela adotada da superficie: %dx%d\n", telaW, telaH);
        }
      } else printf("[tpk] eglQuerySurface indisponivel\n");
    }
    fflush(stdout);
  }
  pthread_mutex_lock(&trava);
  if (vez == VEZ_APP) {                 // o app ainda desenha o quadro anterior
    r = terminou ? -1 : 0;
    nPulados++;
    pthread_mutex_unlock(&trava);
    return r;
  }
  if (!nuiCorrente) { eglMakeCurrent(dpy, sup, sup, ctx); nuiCorrente = 1; }
  if (pendente) { pendente = 0; pthread_mutex_unlock(&trava); nQuadros++; return 1; }
  if (terminou) { pthread_mutex_unlock(&trava); return -1; }
  if (!appEsperando) {
    // Arranque: o app ainda nao chegou ao primeiro quadro. No GLWindow da API8
    // (que troca de qualquer jeito) limpa para preto em vez de mostrar lixo.
    pthread_mutex_unlock(&trava);
    // API8 swaps even on return 0. A black clear is not an app frame: keep
    // the host's first-frame watchdog armed until the app actually draws.
    if (esperaMs < 0) {
#ifdef NV_TPK40
      // A janela GL do 4/5 e translucida e o plano do player pode ja estar no
      // ar (o trailer da home sai antes do primeiro quadro do app): um clear
      // opaco tamparia o video ate o app desenhar. Alfa 0: o que houver atras
      // segue visivel, e nunca lixo do buffer velho (o "chuvisco").
      glClearColor(0, 0, 0, 0);
      glClear(GL_COLOR_BUFFER_BIT);
      return 1; // TVGLApplication stops callbacks on false (Tizen 4/5).
#else
      glClearColor(0, 0, 0, 1); glClear(GL_COLOR_BUFFER_BIT);
#endif
    }
    return 0;
  }
  eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
  nuiCorrente = 0;
  vez = VEZ_APP;
  pthread_cond_broadcast(&mudou);
  if (esperaMs < 0) {
    while (vez == VEZ_APP && !terminou) pthread_cond_wait(&mudou, &trava);
  } else {
    struct timespec ate;
    clock_gettime(CLOCK_REALTIME, &ate);
    ate.tv_nsec += (long)esperaMs * 1000000L;
    ate.tv_sec += ate.tv_nsec / 1000000000L;
    ate.tv_nsec %= 1000000000L;
    while (vez == VEZ_APP && !terminou)
      if (pthread_cond_timedwait(&mudou, &trava, &ate) != 0) break;
  }
  if (vez == VEZ_APP) {                  // passou do prazo: o app segue com o contexto
    r = terminou ? -1 : 0;
    nPulados++;
    pthread_mutex_unlock(&trava);
    return r;
  }
  eglMakeCurrent(dpy, sup, sup, ctx);
  nuiCorrente = 1;
  r = pendente ? 1 : (terminou ? -1 : 0);
  pendente = 0;
  pthread_mutex_unlock(&trava);
  if (r == 1 && (++nQuadros % 600) == 0) {
    printf("[tpk] quadros=%u pulados=%u\n", nQuadros, nPulados);
    fflush(stdout);
  }
  return r;
}

// ================= OWN WINDOW (tpk_janela.c, mpv test branch) =================
// No framework thread: the app thread makes and keeps its own EGL context on
// the window tpk_janela.c opened, and swaps itself. While the window is hidden
// (OnPause, iconified) it does not swap: eglSwapBuffers on a hidden Wayland
// surface can wait for a frame callback that never comes.
int tpk_janela_propria(void);
void *tpk_janela_wl_display(void);
void *tpk_janela_egl_nativo(void);
void tpk_janela_tamanho(int *w, int *h);
const char *tpk_janela_modo_nome(void);
static volatile int ocultaPropria;   // 1 = hidden: the app thread waits in tpk_gl_trocar
static int glesVersao;
static unsigned propQuadros;
void tpk_janela_visivel(int visivel, const char *porque) {
  pthread_mutex_lock(&trava);
  if (ocultaPropria == !visivel) { pthread_mutex_unlock(&trava); return; }
  ocultaPropria = !visivel;
  pthread_cond_broadcast(&mudou);
  pthread_mutex_unlock(&trava);
  printf("[janela] drawing %s (%s)\n", visivel ? "resumed" : "paused", porque);
  fflush(stdout);
}
// Host OnPause(0) / OnResume(1).
__attribute__((visibility("default")))
void nv_tpk_visivel(int visivel) { tpk_janela_visivel(visivel, visivel ? "resume" : "pause"); }

static void *propriaCriar(void) {
  EGLint maj = 0, min = 0, n = 0, R = 0, G = 0, B = 0, A = 0;
  EGLConfig cfg;
  char b[300];
  static const EGLint pede[] = { EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8,
                                 EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT, EGL_NONE };
  static const EGLint ctx3[] = { 0x3098 /*EGL_CONTEXT_CLIENT_VERSION*/, 3, EGL_NONE };
  static const EGLint ctx2[] = { 0x3098, 2, EGL_NONE };
  nv_tpk40_etapa("begin app-context own-window");
  if (!tpkEgl.GetDisplay || !tpkEgl.Initialize || !tpkEgl.CreateWindowSurface || !tpkEgl.CreateContext || !tpkEgl.SwapBuffers) {
    snprintf(erro, sizeof erro, "libEGL missing a call for the own window"); nv_tpk40_etapa(erro); return NULL;
  }
  dpy = eglGetDisplay((EGLNativeDisplayType)tpk_janela_wl_display());
  snprintf(b, sizeof b, "%s egl-display %p (0x%x)", dpy != EGL_NO_DISPLAY ? "ok" : "fail", dpy, eglGetError());
  nv_tpk40_etapa(b);
  if (dpy == EGL_NO_DISPLAY) { snprintf(erro, sizeof erro, "%s", b); return NULL; }
  if (!eglInitialize(dpy, &maj, &min)) {
    snprintf(erro, sizeof erro, "fail egl-initialize 0x%x", eglGetError()); nv_tpk40_etapa(erro); return NULL;
  }
  if (tpkEgl.BindAPI) eglBindAPI(0x30A0 /*EGL_OPENGL_ES_API*/);
  if (!eglChooseConfig(dpy, pede, &cfg, 1, &n) || n < 1) {
    snprintf(erro, sizeof erro, "fail egl-config RGBA8888 n=%d 0x%x", (int)n, eglGetError()); nv_tpk40_etapa(erro); return NULL;
  }
  eglGetConfigAttrib(dpy, cfg, EGL_RED_SIZE, &R); eglGetConfigAttrib(dpy, cfg, EGL_GREEN_SIZE, &G);
  eglGetConfigAttrib(dpy, cfg, EGL_BLUE_SIZE, &B); eglGetConfigAttrib(dpy, cfg, EGL_ALPHA_SIZE, &A);
  snprintf(b, sizeof b, "ok egl-config EGL %d.%d R%d G%d B%d A%d", (int)maj, (int)min, (int)R, (int)G, (int)B, (int)A);
  nv_tpk40_etapa(b);
  sup = eglCreateWindowSurface(dpy, cfg, (EGLNativeWindowType)tpk_janela_egl_nativo(), NULL);
  if (sup == EGL_NO_SURFACE) {
    snprintf(erro, sizeof erro, "fail egl-surface 0x%x", eglGetError()); nv_tpk40_etapa(erro); return NULL;
  }
  nv_tpk40_etapa("ok egl-surface");
  // GLES 3 first: libplacebo (mpv) wants 3.0; Nuvio's ES2 shaders run in both.
  ctx = eglCreateContext(dpy, cfg, EGL_NO_CONTEXT, ctx3);
  glesVersao = 3;
  if (ctx == EGL_NO_CONTEXT) {
    EGLint e3 = eglGetError();
    ctx = eglCreateContext(dpy, cfg, EGL_NO_CONTEXT, ctx2);
    glesVersao = 2;
    snprintf(b, sizeof b, "note egl-context GLES3 refused 0x%x, GLES2 %s", e3, ctx != EGL_NO_CONTEXT ? "ok" : "refused too");
    nv_tpk40_etapa(b);
  }
  if (ctx == EGL_NO_CONTEXT || !eglMakeCurrent(dpy, sup, sup, ctx)) {
    snprintf(erro, sizeof erro, "fail egl-context 0x%x", eglGetError()); nv_tpk40_etapa(erro); return NULL;
  }
  if (tpkEgl.SwapInterval) eglSwapInterval(dpy, 0);   // vsync dropped Tizen 9 to 3 fps
  { EGLint sw = 0, sh = 0;
    if (tpkEgl.QuerySurface) { eglQuerySurface(dpy, sup, EGL_WIDTH, &sw); eglQuerySurface(dpy, sup, EGL_HEIGHT, &sh); }
    snprintf(b, sizeof b, "ok egl-context GLES%d surface %dx%d app %dx%d window %s app-thread", glesVersao,
             (int)sw, (int)sh, telaW, telaH, tpk_janela_modo_nome());
    nv_tpk40_etapa(b);
    if (sw >= 640 && sh >= 360 && ((int)sw != telaW || (int)sh != telaH)) { telaW = (int)sw; telaH = (int)sh; } }
  printf("[tpk] own window: GL_VERSION=%s GL_RENDERER=%s\n", (const char *)glGetString(GL_VERSION),
         (const char *)glGetString(GL_RENDERER));
  printf("[tpk] own window: GL_EXTENSIONS=%s\n", (const char *)glGetString(GL_EXTENSIONS));
  fflush(stdout);
  glClearColor(0, 0, 0, 1);
  glClear(GL_COLOR_BUFFER_BIT);
  nv_tpk40_etapa("ok app-context");
  return (void *)1;
}
int tpk_gles_versao(void) { return glesVersao; }

// STRAIGHTEN PASS (plyn docs/tizen.md: the video plane mixes STRAIGHT alpha;
// our blend writes premultiplied RGB). On NUI 8/9 the host told DALi "our RGB
// is premultiplied" while libass drew (tpkborda.c, Exibe.cs). The own window
// has no DALi: while tpkborda says so, the frame is divided by its alpha in
// place before the swap. Copy to a texture, draw back with blending off.
static volatile int endireitarQuer;
void tpk_endireitar(int quer) { endireitarQuer = quer; }
void gfx_estado_externo(void);
static void endireitar(void) {
  static GLuint prog, tex, vbo;
  static int falhou, tw, th, logado;
  static GLint uTex;
  GLint vp[4];
  if (falhou) return;
  if (!prog) {
    static const char *vs = "attribute vec2 p; varying vec2 t; void main(){ t = p * 0.5 + 0.5; gl_Position = vec4(p, 0.0, 1.0); }";
    static const char *fs = "precision mediump float; varying vec2 t; uniform sampler2D s;"
                            "void main(){ vec4 c = texture2D(s, t); gl_FragColor = c.a > 0.0 ? vec4(c.rgb / c.a, c.a) : vec4(0.0); }";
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
    if (!ok) { falhou = 1; printf("[janela] straighten pass: program failed, pass off\n"); fflush(stdout); return; }
    uTex = glGetUniformLocation(prog, "s");
    glGenBuffers(1, &vbo);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof q, q, GL_STATIC_DRAW);
    glGenTextures(1, &tex);
  }
  glGetIntegerv(GL_VIEWPORT, vp);
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  glViewport(0, 0, telaW, telaH);
  glActiveTexture(GL_TEXTURE0);
  glBindTexture(GL_TEXTURE_2D, tex);
  if (tw != telaW || th != telaH) {
    tw = telaW; th = telaH;
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, tw, th, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  }
  glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, tw, th);
  glDisable(GL_BLEND);
  glDisable(GL_SCISSOR_TEST);
  glUseProgram(prog);
  glUniform1i(uTex, 0);
  glBindBuffer(GL_ARRAY_BUFFER, vbo);
  glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, (const void *)0);
  glEnableVertexAttribArray(0);
  glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
  glEnable(GL_BLEND);
  glViewport(vp[0], vp[1], vp[2], vp[3]);
  gfx_estado_externo();
  if (!logado) { logado = 1; printf("[janela] straighten pass ran (first time, %dx%d)\n", tw, th); fflush(stdout); }
}

static void propriaTrocar(void) {
  if (endireitarQuer) { video_mpv_migalha("straighten begin"); endireitar(); video_mpv_migalha("straighten done"); }
  video_mpv_migalha("swap begin");
  if (!eglSwapBuffers(dpy, sup)) {
    static int avisou;
    if (avisou++ < 5) { printf("[tpk] eglSwapBuffers failed 0x%x\n", eglGetError()); fflush(stdout); }
  }
  video_mpv_migalha("swap done");
  if (++propQuadros == 1) { nv_tpk40_etapa("ok first-frame"); nv_tpk40_etapa("begin steady-frames"); }
  else if (propQuadros == 30) nv_tpk40_etapa("ok steady-frames");
  else if (propQuadros % 3600 == 0) { printf("[tpk] own window frames=%u\n", propQuadros); fflush(stdout); }
  // Background / low memory, and the hidden window: wait here, as the NUI
  // path waited for its turn.
  pthread_mutex_lock(&trava);
  for (;;) {
    if (cicloPendente) {
      Uint32 tipo = cicloPendente == 2 ? SDL_APP_LOWMEMORY : SDL_APP_WILLENTERBACKGROUND;
      cicloPendente = 0;
      pthread_mutex_unlock(&trava);
      player_ciclo_evento(tipo);
      pthread_mutex_lock(&trava);
      continue;
    }
    if (!ocultaPropria) break;
    { struct timespec ate;
      clock_gettime(CLOCK_REALTIME, &ate);
      ate.tv_nsec += 200 * 1000000L;
      if (ate.tv_nsec >= 1000000000L) { ate.tv_sec++; ate.tv_nsec -= 1000000000L; }
      pthread_cond_timedwait(&mudou, &trava, &ate); }
  }
  pthread_mutex_unlock(&trava);
}

void *tpk_gl_criar(void) {
  etapasAnteriorParaLog();   // o main() ja abriu o nuvio.log a esta altura
  if (tpk_janela_propria()) return propriaCriar();
  nv_tpk40_etapa("begin app-context");
  appEsperaVez(0);
  if (!eglMakeCurrent(dpy, sup, sup, ctx)) {
    printf("[tpk] eglMakeCurrent no fio do app falhou: 0x%x\n", eglGetError());
    snprintf(erro, sizeof erro, "eglMakeCurrent no fio do app falhou: 0x%x", eglGetError());
    nv_tpk40_etapa(erro); nv_tpk40_etapa("fail app-context");
    return NULL;
  }
  nv_tpk40_etapa("ok app-context");
  return (void *)1;
}

int tpk_gl_intervalo(int intervalo) {
  /* Called on the app thread while it owns the framework EGL context.
   * API9+ already disables vsync: preserve that host configuration. */
  if (tpk_janela_propria()) return tpkEgl.SwapInterval && tpkEgl.SwapInterval(dpy, 0) ? 0 : -1;
  return tpkEgl.SwapInterval && tpkEgl.SwapInterval(dpy, swapZero ? 0 : intervalo) ? 0 : -1;
}

void tpk_gl_trocar(void) {
  if (tpk_janela_propria()) { propriaTrocar(); return; }
  eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
  appEsperaVez(1);
  eglMakeCurrent(dpy, sup, sup, ctx);
}

void *tpk_gl_corrente(void) {
  if (!tpkEgl.GetCurrentContext) return NULL;
  EGLContext c = eglGetCurrentContext();
  return c == EGL_NO_CONTEXT ? NULL : (void *)c;
}

void tpk_tamanho(int *w, int *h) {
  if (w) *w = telaW;
  if (h) *h = telaH;
}

int tpk_gl_atributo(SDL_GLattr a, int *v) {
  EGLint val = -1, id = 0;
  EGLConfig cfg;
  EGLint n = 0, pede[] = { EGL_CONFIG_ID, 0, EGL_NONE };
  EGLint qual;
  switch (a) {
    case SDL_GL_RED_SIZE:   qual = EGL_RED_SIZE; break;
    case SDL_GL_GREEN_SIZE: qual = EGL_GREEN_SIZE; break;
    case SDL_GL_BLUE_SIZE:  qual = EGL_BLUE_SIZE; break;
    case SDL_GL_ALPHA_SIZE: qual = EGL_ALPHA_SIZE; break;
    default: if (v) *v = 0; return -1;
  }
  eglQueryContext(dpy, ctx, EGL_CONFIG_ID, &id);
  pede[1] = id;
  if (eglChooseConfig(dpy, pede, &cfg, 1, &n) && n == 1)
    eglGetConfigAttrib(dpy, cfg, qual, &val);
  if (v) *v = val;
  return 0;
}

__attribute__((visibility("default")))
void nv_tpk_ciclo(int memoria) {
  tpk_vida_evento("cycle %s", memoria ? "low-memory (release caches)" : "background (pause)");
  // Rendering may already be suspended: wake the app thread without needing GL.
  pthread_mutex_lock(&trava);
  cicloPendente = memoria ? 2 : 1;
  pthread_cond_broadcast(&mudou);
  pthread_mutex_unlock(&trava);
}

// Tecla do controle, pelo nome que o NUI da (Key.KeyPressedName). Vem do fio
// principal do .NET; SDL_PushEvent e seguro de qualquer fio.
__attribute__((visibility("default")))
void nv_tpk_tecla(const char *nome, int apertou) {
  // A tabela mora em tpkteclas.c, para o simulador do Mac usar a mesma.
  SDL_Event e;
  if (!nome) return;
  if (apertou) tpkdesp_tecla(nome);
  if (tpkteclas_evento(nome, apertou, &e)) SDL_PushEvent(&e);
}
#endif
