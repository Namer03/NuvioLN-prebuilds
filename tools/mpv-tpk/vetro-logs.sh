#!/bin/sh
# Read-only log collection for the mpv test build (NuvioTpk60 / NuvioTpk), run by
# the owner through vetro's root shell AFTER a test. It only reads: it writes no
# file on the TV, changes no setting and starts or stops nothing. Everything goes
# to stdout; copy the output from the vetro dashboard (or pipe it to the PC).
#
#   sh vetro-logs.sh            # whole report
#   sh vetro-logs.sh 2000       # keep the last 2000 dlog lines (default 4000)
#
# Sections: app process + memory cgroup, dlog filtered (resourced / AMD /
# launchpad / esplus / NUVIO / mpv / ecore / wayland), dmesg OOM lines, the crash
# folder listing, and the app's data/ text files (steps, logs, settings).
PKG=NuvioTV002.Nuvio
DADOS=/opt/usr/home/owner/apps_rw/$PKG/data
LINHAS=${1:-4000}

titulo() { echo; echo "===== $* ====="; }

titulo "when / device"
date 2>/dev/null
cat /etc/tizen-release 2>/dev/null | head -5
uname -a 2>/dev/null
cat /proc/meminfo 2>/dev/null | grep -E "^(MemTotal|MemFree|MemAvailable|Cached|SwapTotal|SwapFree|CmaTotal|CmaFree):"

titulo "app process"
PIDS=""
for d in /proc/[0-9]*; do
  c=$(tr '\0' ' ' < "$d/cmdline" 2>/dev/null)
  case "$c" in *NuvioTpk*|*$PKG*) PIDS="$PIDS ${d#/proc/}"; echo "pid ${d#/proc/}: $c" ;; esac
done
[ -n "$PIDS" ] || echo "app not running (normal after it closed or crashed)"
for p in $PIDS; do
  titulo "pid $p status / cgroup"
  grep -E "^(Name|State|Uid|VmPeak|VmSize|VmHWM|VmRSS|RssAnon|RssFile|VmSwap|Threads):" /proc/$p/status 2>/dev/null
  cat /proc/$p/oom_score_adj 2>/dev/null | sed "s/^/oom_score_adj /"
  cat /proc/$p/cgroup 2>/dev/null
  cg=$(grep -E ":memory:" /proc/$p/cgroup 2>/dev/null | cut -d: -f3)
  if [ -n "$cg" ] && [ -d "/sys/fs/cgroup/memory$cg" ]; then
    for f in usage_in_bytes max_usage_in_bytes limit_in_bytes memsw.limit_in_bytes failcnt; do
      [ -r "/sys/fs/cgroup/memory$cg/memory.$f" ] && echo "memory.$f $(cat "/sys/fs/cgroup/memory$cg/memory.$f")"
    done
    grep -E "^(total_)?(rss|cache|swap|mapped_file|inactive_file|active_file) " "/sys/fs/cgroup/memory$cg/memory.stat" 2>/dev/null
  fi
  ls -l /proc/$p/fd 2>/dev/null | wc -l | sed "s/^/open fds /"
  grep -E "libmpv|libnuvio|esplus|libav|libGLES|libEGL|wayland|ecore" /proc/$p/maps 2>/dev/null | awk '{print $6}' | sort -u
done

titulo "memory cgroups for the app (also when it is gone)"
for d in /sys/fs/cgroup/memory/*/*$PKG* /sys/fs/cgroup/memory/*$PKG*; do
  [ -d "$d" ] || continue
  echo "$d"
  for f in usage_in_bytes max_usage_in_bytes limit_in_bytes failcnt; do
    [ -r "$d/memory.$f" ] && echo "  memory.$f $(cat "$d/memory.$f")"
  done
done

titulo "dlog (last $LINHAS matching lines)"
if command -v dlogutil >/dev/null 2>&1; then
  dlogutil -d -v threadtime 2>/dev/null \
    | grep -iE "resourced|AMD|launchpad|esplus|espp|NUVIO|mpv|$PKG|ecore_wl|wayland|imf|isf|lowmem|oom|player|tbm|dotnet|crash|resource|rsc|rm_|kill|signal|not respond|watchdog" \
    | tail -n "$LINHAS"
else
  echo "dlogutil not found"
fi

titulo "dmesg OOM / kill lines"
dmesg 2>/dev/null | grep -iE "oom|out of memory|killed process|lowmem|low memory|sigkill|segfault|$PKG|NuvioTpk" | tail -n 200

titulo "crash folder"
for d in /opt/usr/share/crash /opt/usr/share/crash/dump /opt/usr/share/crash/info; do
  [ -d "$d" ] && { echo "$d:"; ls -la "$d" 2>/dev/null | tail -n 40; }
done
for f in $(ls -t /opt/usr/share/crash/info/*Nuvio* /opt/usr/share/crash/info/*dotnet* 2>/dev/null | head -3); do
  case "$f" in *.info|*.txt|*.log) echo "--- $f"; head -c 20000 "$f" ;; esac
done

titulo "app data/ files"
if [ -d "$DADOS" ]; then
  ls -la "$DADOS" 2>/dev/null
  # .json is left out on purpose: settings and accounts live there (tokens).
  for f in "$DADOS"/*.txt "$DADOS"/*.log; do
    [ -f "$f" ] || continue
    case "$f" in *token*|*auth*|*senha*|*password*|*cookie*|*conta*|*account*) echo "--- $f (skipped: may hold sign-in data)"; continue ;; esac
    echo "--- $f ($(wc -c < "$f") bytes, last 400 lines)"
    case "$f" in
      *nuvio*.log)
        echo "--- mpv / player / window lines from the whole file"
        grep -nE "mpv|esplus|\[janela\]|\[etapa\]|\[aspecto\]|queda|crash|signal|hwdec|vd_|ao_|END_FILE|error|fail" "$f" | tail -n 3000
        echo "--- last 600 lines"
        tail -n 600 "$f" ;;
      *) tail -n 400 "$f" ;;
    esac
  done
else
  echo "no $DADOS"
fi

titulo "end"
