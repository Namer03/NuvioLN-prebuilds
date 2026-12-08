#!/bin/bash
# libmpv.so for the mpv engine of the Samsung .tpk (Tizen 6.0 and 8+: NuvioTpk60,
# NuvioTpk). Plan: claude/mpv-tizen-PLAN.md in the project.
#
#   bash tools/mpv-tpk/build.sh [dir]     # default ~/.nuvio-mpv-tpk
#
# Source: the owner's fork of KhooLy's mpv (github.com/Namer03/mpv), branch
# nuvio/khooly-tizen, pinned below: KhooLy's mpv (his gpu-next fork, branch
# tizen-esplus) with upstream mpv master merged in, our Tizen work on top
# (esplus fixes, HDR10+, Hi10P on the CPU, "mpv draws", the split subtitle
# render), FFmpeg master 2fd6d21f76 + our 10-bit H.264 NEON, mpvNova-libass
# 6dc26f5d55 + libass-nv + KhooLy's render-ahead API, libplacebo master
# pinned. Fixes go back to KhooLy as PRs. Its ci/tizen/build.sh builds a static
# FFmpeg, libass, libplacebo and mbedTLS into one libmpv.so.
#
# Built with the webOS toolchain image (tools/Dockerfile, gcc 14.2, ARMv7 softfp,
# sysroot glibc 2.12), the same route as the P2P engine's libnuvio_engine.so
# (tools/p2p-motor/build-tpk.sh): the .tpk's own image is Debian buster, too old
# for mpv's meson (>= 1.3). libnuvio.so opens libmpv.so with dlopen, from the
# package's lib/ next to it, and talks to it only through the libmpv C API.
#
# Output in <dir>: libmpv.so (stripped), include/mpv/*.h, licenses/, and
# .pin (the commit it was built from).
set -eu
cd "$(dirname "$0")/../.." && source tools/ctr.sh

MPV_REPO=https://github.com/Namer03/mpv.git
MPV_COMMIT=e6796a80b7ef796e5ba65bdadf2d9a5f27797682

W="${1:-${NUVIO_MPV_TPK:-$HOME/.nuvio-mpv-tpk}}"
mkdir -p "$W"
if [ ! -d "$W/mpv/.git" ]; then
  git init -q "$W/mpv"
  git -C "$W/mpv" remote add origin "$MPV_REPO"
fi
git -C "$W/mpv" fetch -q --depth 50 origin nuvio/khooly-tizen
git -C "$W/mpv" checkout -q "$MPV_COMMIT"
FULL=$(git -C "$W/mpv" rev-parse HEAD)

ctr_run --rm --platform linux/arm64 -e JOBS="${NV_JOBS:-4}" -v "$W":/w nuvio-webos-sdk sh -c '
  set -e
  # meson >= 1.3 (bookworm has 1.0), cmake and git for the dependency builds.
  # The buildroot SDK bin dir is on PATH before /usr/bin and carries host tools
  # linked to libssl.so.1.1 (its cmake failed to start): take cmake from pip and
  # git from Debian, both through /usr/local/bin, which comes first.
  apt-get update -qq >/dev/null
  apt-get install -y -qq git python3-pip >/dev/null
  pip3 install -q --break-system-packages "meson>=1.3,<2" "cmake>=3.20,<4" >/dev/null
  ln -sf /usr/bin/git /usr/local/bin/git
  # The SDK pkg-config is the buildroot wrapper: it prefixes its sysroot to every
  # path, so FFmpeg could not use the libxml2 built into /w/build/prefix.
  ln -sf /usr/bin/pkg-config /usr/local/bin/pkg-config
  export PATH=/usr/local/bin:$PATH
  for t in meson cmake git ninja pkg-config; do echo "$t: $(command -v $t)"; done
  meson --version; cmake --version | head -1; git --version
  TIZEN_CROSS_SDK=/opt/arm-webos-linux-gnueabi_sdk-buildroot \
  TIZEN_CROSS_PREFIX=arm-webos-linux-gnueabi- \
  WORK=/w/build bash /w/mpv/ci/tizen/build.sh > /w/build.log 2>&1 || { tail -80 /w/build.log; exit 1; }
  tail -3 /w/build.log
  S=/w/build/out/libmpv.so
  ls -l "$S"
  arm-webos-linux-gnueabi-readelf -d "$S" | grep -E "NEEDED|SONAME"
  echo "highest glibc: $(arm-webos-linux-gnueabi-objdump -T "$S" | grep -o "GLIBC_[0-9.]*" | sort -Vu | tail -1)"
  echo "exported mpv_ functions: $(arm-webos-linux-gnueabi-nm -D --defined-only "$S" | grep -c " T mpv_")"
  arm-webos-linux-gnueabi-readelf -A "$S" | grep -E "Tag_ABI_VFP_args|Tag_CPU_arch:"
'
cp "$W/build/out/libmpv.so" "$W/libmpv.so"
rm -rf "$W/include"; mkdir -p "$W/include"; cp -R "$W/build/out/include/mpv" "$W/include/"
rm -rf "$W/licenses"; mkdir -p "$W/licenses"
cp "$W/mpv/LICENSE.GPL" "$W/licenses/mpv-LICENSE.GPL" 2>/dev/null || true
cp "$W/mpv/Copyright" "$W/licenses/mpv-Copyright" 2>/dev/null || true
printf "%s\n" "$FULL" > "$W/.pin"
echo "libmpv.so from $FULL in $W"
