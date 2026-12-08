# libass for the Android .apk

`libass-nv-6dc26f5d55.patch` applies to Laskco/mpvNova-libass `6dc26f5d55`
(2026-12-08). It is the same patch as Namer03/mpv `third_party/` (branch
`nuvio/khooly-tizen`), so Nuvio's Android engine, Nuvio's Tizen libmpv and
Fluxa's libmpv (Tizen and Android) share one libass:

- our libass-nv (split render, sign/dialogue keys, armv7 NEON, blur helpers),
  as in `tools/tpk/libass-hybrid/hybrid.patch`;
- from KhooLy/libass: the stateless renderer + history check (mpv's
  render-ahead), the parser fast path, the Android font provider, the
  parser-state and fonts-dir fixes.

Dev tree: WSL `~/nuvio-build/libass-merge`, branch `nuvio/merge`; the patch is
`git diff 6dc26f5d55..nuvio/merge`.

`tools/android/libass.sh` builds it with `tools/tpk/libass-hybrid/cflags` plus
`-DASS_NO_ANDROID_FONTS`: this engine brings its own fonts (assrender.c,
ASS_FONTPROVIDER_AUTODETECT), so the system font matching stays off and fonts
behave as before. The other Nuvio builds (.tpk, LG) still use the hybrid
patch on `6a7c6c9`.
