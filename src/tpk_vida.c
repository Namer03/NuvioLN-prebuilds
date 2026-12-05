// LIFECYCLE TRACE of the own-window .tpk (mpv test packages, 2026-12-05).
//
// Why: on a Tizen 6 test the mpv build showed video and subtitles, then the
// process was gone ("it kills itself"), with no crash. To tell WHO ended it,
// this writes data/tpk-vida.txt with unbuffered write(2), so every line is in
// the kernel the moment it is written and survives even a SIGKILL:
//   - a "beat" every second: wall clock, process memory (VmRSS/VmSize/threads),
//     the memory cgroup (usage / limit / failcnt), MemAvailable, mpv state;
//     the LAST beat before the end is the time of death and the memory then;
//   - every lifecycle event: host steps (pause/resume/terminate/exit/low
//     memory/appcontrol), native steps, window events, mpv start/end/shutdown;
//   - termination signals (TERM/INT/HUP/QUIT/USR1/USR2) with the SENDER's pid,
//     uid and /proc/<pid>/comm, then the signal goes on to whoever had it;
//   - exit() through atexit (a forced _exit writes its own host step first).
// A kill by SIGKILL leaves only the last beat: then dlog (resourced/AMD) in
// the vetro script names the killer. Only started with the own window.
#ifdef NV_TPK
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

void video_mpv_resumo(char *b, size_t n);

static int vidaFd = -1;
static volatile sig_atomic_t vidaVivo;
static struct sigaction vidaVelho[32];
static const int vidaSinais[] = { SIGTERM, SIGINT, SIGHUP, SIGQUIT, SIGUSR1, SIGUSR2 };

static long long monoMs(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static void escrever(const char *b, size_t n) {
  if (vidaFd >= 0) (void)!write(vidaFd, b, n);
}

// "HH:MM:SS.mmm t=<monotonic ms> " in front of every line.
static int carimbo(char *b, size_t n) {
  struct timespec w;
  struct tm tm;
  clock_gettime(CLOCK_REALTIME, &w);
  localtime_r(&w.tv_sec, &tm);
  return snprintf(b, n, "%02d:%02d:%02d.%03ld t=%lld ", tm.tm_hour, tm.tm_min, tm.tm_sec,
                  w.tv_nsec / 1000000, monoMs());
}

void tpk_vida_evento(const char *fmt, ...) {
  char b[900];
  int k;
  va_list ap;
  if (vidaFd < 0 || !fmt) return;
  k = carimbo(b, sizeof b);
  va_start(ap, fmt);
  k += vsnprintf(b + k, sizeof b - (size_t)k - 1, fmt, ap);
  va_end(ap);
  if (k > (int)sizeof b - 2) k = (int)sizeof b - 2;
  while (k > 0 && (b[k - 1] == '\n' || b[k - 1] == '\r')) k--;
  b[k++] = '\n';
  escrever(b, (size_t)k);
}

// ---------------------------------------------------------------- signals
// Async-signal-safe only: no stdio, no malloc. Number formatting by hand.
static size_t numero(char *d, long long v) {
  char t[24];
  size_t n = 0, i = 0;
  int neg = v < 0;
  unsigned long long u = neg ? (unsigned long long)(-v) : (unsigned long long)v;
  do { t[n++] = (char)('0' + u % 10); u /= 10; } while (u && n < sizeof t);
  if (neg) d[i++] = '-';
  while (n) d[i++] = t[--n];
  return i;
}
static size_t texto(char *d, const char *s) { size_t i = 0; while (s[i]) { d[i] = s[i]; i++; } return i; }

static void vidaSinal(int sig, siginfo_t *si, void *ctx) {
  char b[256], comm[64], caminho[48];
  size_t k = 0;
  int idx = sig < 32 ? sig : 0;
  struct sigaction *v = &vidaVelho[idx];
  int saved = errno;
  k += texto(b + k, "SIGNAL ");
  k += numero(b + k, sig);
  k += texto(b + k, " t=");
  k += numero(b + k, monoMs());
  k += texto(b + k, " from pid ");
  k += numero(b + k, si ? si->si_pid : -1);
  k += texto(b + k, " uid ");
  k += numero(b + k, si ? (long long)si->si_uid : -1);
  k += texto(b + k, " code ");
  k += numero(b + k, si ? si->si_code : 0);
  if (si && si->si_pid > 0) {
    size_t c = texto(caminho, "/proc/");
    int fd;
    c += numero(caminho + c, si->si_pid);
    c += texto(caminho + c, "/comm");
    caminho[c] = 0;
    fd = open(caminho, O_RDONLY);
    if (fd >= 0) {
      ssize_t r = read(fd, comm, sizeof comm - 1);
      close(fd);
      if (r > 0) {
        while (r > 0 && (comm[r - 1] == '\n' || comm[r - 1] == 0)) r--;
        comm[r] = 0;
        k += texto(b + k, " (");
        k += texto(b + k, comm);
        k += texto(b + k, ")");
      }
    }
  }
  k += texto(b + k, " tid ");
  k += numero(b + k, (long long)syscall(SYS_gettid));
  b[k++] = '\n';
  escrever(b, k);
  (void)!write(STDOUT_FILENO, "[vida] ", 7);
  (void)!write(STDOUT_FILENO, b, k);
  errno = saved;
  // Hand the signal on, as if we were not here.
  if (v->sa_flags & SA_SIGINFO) { if (v->sa_sigaction) v->sa_sigaction(sig, si, ctx); return; }
  if (v->sa_handler == SIG_IGN) return;
  if (v->sa_handler == SIG_DFL) {
    struct sigaction d;
    memset(&d, 0, sizeof d);
    d.sa_handler = SIG_DFL;
    sigemptyset(&d.sa_mask);
    sigaction(sig, &d, NULL);
    raise(sig);
    return;
  }
  v->sa_handler(sig);
}

static void vidaSaida(void) { tpk_vida_evento("EXIT exit() called (atexit), tid %ld", (long)syscall(SYS_gettid)); }

// ---------------------------------------------------------------- beat
static long long lerNumero(const char *arq) {
  char b[64];
  int fd = open(arq, O_RDONLY);
  ssize_t r;
  if (fd < 0) return -1;
  r = read(fd, b, sizeof b - 1);
  close(fd);
  if (r <= 0) return -1;
  b[r] = 0;
  return atoll(b);
}
static long long campoKb(const char *arq, const char *nome) {
  char b[4096], *p;
  int fd = open(arq, O_RDONLY);
  ssize_t r;
  if (fd < 0) return -1;
  r = read(fd, b, sizeof b - 1);
  close(fd);
  if (r <= 0) return -1;
  b[r] = 0;
  p = strstr(b, nome);
  return p ? atoll(p + strlen(nome)) : -1;
}

static void *batida(void *arg) {
  char cg[256] = "", uso[320], lim[320], fal[320], mpv[200];
  (void)arg;
  // Our memory cgroup path (cgroup v1 line "N:memory:/path").
  {
    char b[2048];
    int fd = open("/proc/self/cgroup", O_RDONLY);
    if (fd >= 0) {
      ssize_t r = read(fd, b, sizeof b - 1);
      close(fd);
      if (r > 0) {
        char *p, *e;
        b[r] = 0;
        p = strstr(b, ":memory:");
        if (p) { p += 8; e = strchr(p, '\n'); if (e) *e = 0; snprintf(cg, sizeof cg, "%s", p); }
      }
    }
  }
  snprintf(uso, sizeof uso, "/sys/fs/cgroup/memory%s/memory.usage_in_bytes", cg);
  snprintf(lim, sizeof lim, "/sys/fs/cgroup/memory%s/memory.limit_in_bytes", cg);
  snprintf(fal, sizeof fal, "/sys/fs/cgroup/memory%s/memory.failcnt", cg);
  tpk_vida_evento("beat thread up, memory cgroup '%s'", cg[0] ? cg : "(none)");
  while (vidaVivo) {
    long long u = lerNumero(uso), l = lerNumero(lim), f = lerNumero(fal);
    mpv[0] = 0;
    video_mpv_resumo(mpv, sizeof mpv);
    tpk_vida_evento("beat rss=%lldkB vsz=%lldkB thr=%lld cg=%lldMB/%lldMB failcnt=%lld avail=%lldkB %s",
                    campoKb("/proc/self/status", "VmRSS:"), campoKb("/proc/self/status", "VmSize:"),
                    campoKb("/proc/self/status", "Threads:"),
                    u >= 0 ? u >> 20 : -1, l >= 0 ? l >> 20 : -1, f,
                    campoKb("/proc/meminfo", "MemAvailable:"), mpv);
    sleep(1);
  }
  return NULL;
}

void tpk_vida_iniciar(const char *dados) {
  char arq[600], ant[600];
  pthread_t t;
  struct sigaction sa;
  if (vidaFd >= 0 || !dados) return;
  snprintf(arq, sizeof arq, "%s/tpk-vida.txt", dados);
  snprintf(ant, sizeof ant, "%s/tpk-vida-anterior.txt", dados);
  rename(arq, ant);   // the previous session's trace stays one launch
  vidaFd = open(arq, O_WRONLY | O_CREAT | O_TRUNC | O_APPEND | O_CLOEXEC, 0644);
  if (vidaFd < 0) return;
  tpk_vida_evento("start pid %ld", (long)getpid());
  memset(&sa, 0, sizeof sa);
  sa.sa_sigaction = vidaSinal;
  sa.sa_flags = SA_SIGINFO | SA_RESTART;
  sigemptyset(&sa.sa_mask);
  for (size_t i = 0; i < sizeof vidaSinais / sizeof *vidaSinais; i++)
    sigaction(vidaSinais[i], &sa, &vidaVelho[vidaSinais[i]]);
  atexit(vidaSaida);
  vidaVivo = 1;
  if (pthread_create(&t, NULL, batida, NULL) == 0) pthread_detach(t);
  printf("[vida] lifecycle trace in %s (beat 1 s, signals, exit)\n", arq);
  fflush(stdout);
}
#endif
