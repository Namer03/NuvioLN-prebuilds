# Fontes distribuídas no Nuvio

Inter Display continua sendo o padrão da interface. As famílias adicionais são Montserrat, Roboto e Atkinson Hyperlegible Next. A seleção da interface e a seleção das legendas são independentes. A primeira fica em Aparência → Fonte da interface; a segunda permanece no painel de estilo da legenda do player. Legendas ASS renderizadas pelo libass mantêm a tipografia definida no arquivo.

Montserrat é uma alternativa de estética geométrica para a proposta visual solicitada. Não é Netflix Sans e não é apresentada como fonte oficial da Netflix.

Os arquivos adicionais são estáticos, fornecidos pelos autores, nos pesos Regular (400), Medium (500) e Bold (700). Nenhum peso foi simulado ou gerado nesta inclusão. As licenças SIL OFL 1.1 acompanham cada família em `deploy/app/fonts/*-OFL.txt`.

## Procedência

- [JulietaUla/Montserrat](https://github.com/JulietaUla/Montserrat/tree/555facfb2a18c72c3c0380f0d9c0f060453a9058) — commit `555facfb2a18c72c3c0380f0d9c0f060453a9058`.
- [googlefonts/atkinson-hyperlegible-next](https://github.com/googlefonts/atkinson-hyperlegible-next/tree/7925f50f649b3813257faf2f4c0b381011f434f1) — commit `7925f50f649b3813257faf2f4c0b381011f434f1`.
- [Roboto v3.016](https://github.com/googlefonts/roboto-3-classic/releases/tag/v3.016) — arquivos `hinted/static/` do pacote oficial.
- [Atkinson Hyperlegible, Braille Institute](https://www.brailleinstitute.org/freefont/) — apresentação da família pelos responsáveis.

## Integridade

| Arquivo | Bytes | SHA-256 |
|---|---:|---|
| `AtkinsonHyperlegibleNext-Bold.ttf` | 66792 | `994414047df66bb4998d01c1cb1eeb4a2ddc4622d1aa56bbb8adbeca7645b041` |
| `AtkinsonHyperlegibleNext-Medium.ttf` | 67080 | `dd50b08b3c560846097d23baaaf6a97ffa20dd077115d23c59df68083b9ea05e` |
| `AtkinsonHyperlegibleNext-Regular.ttf` | 65068 | `88ed5c31a71584c7772963b02d04bef1eb7e3d2e9c8b9cb204339b1f82cf432c` |
| `Montserrat-Bold.ttf` | 454864 | `bc6e854971cea46b463be6f9eef4d9cd52f51cfc1fc0dd90c9d3e6483dc0ec61` |
| `Montserrat-Medium.ttf` | 447320 | `dae47428bb041f9716604e0e07b5b0c8585b3bdd8183362f75c69fe7bb3cfaf4` |
| `Montserrat-Regular.ttf` | 445928 | `3e8abe50c44c82e2242e97d1ec8c0d385c4890cdc50447bcdb8605c81a38cfb2` |
| `Roboto-Bold.ttf` | 465944 | `44f13e570a8b3fc42240abfcb3d72fe298f3dd6a25db0c78d0c2495dbd0e9121` |
| `Roboto-Medium.ttf` | 464100 | `80ce163ec5ecd91a883aa20e80d31dc74971b55cf658dd7c5e8d21f4e9fcb417` |
| `Roboto-Regular.ttf` | 463712 | `9f300202f482ad59f8b13bc3131a295744d14fd530fa3765a0a11ec87264d203` |

Total dos nove arquivos adicionais: 2.940.808 bytes.

## Empacotamento

Os pipelines existentes incluem a pasta `deploy/app/fonts` no pacote nativo e no preload WebAssembly. As licenças devem acompanhar os arquivos de fonte. A inclusão dos arquivos no repositório não comprova instalação nem comportamento na TV.

## Plus Jakarta Sans (legendas, padrão desde 14/11/2026)

The default subtitle font, chosen by the owner to match Stremio: stremio-web sets `font-family: 'PlusJakartaSans', …` on the whole app (`src/App/styles.less`), so Stremio's Tizen app draws subtitles in Plus Jakarta Sans Regular. Only people who never picked a subtitle font get it (`player.c` prefsLer); it is also offered as an interface font (the two lists share the family IDs).

- Source: [tokotype/PlusJakartaSans](https://github.com/tokotype/PlusJakartaSans/tree/18d1cd2f7ea10481919d2f05c1f7064b7307fc26) — commit `18d1cd2f7ea10481919d2f05c1f7064b7307fc26`, static files `fonts/ttf/`, version 2.071. Regular (400), Medium (500), Bold (700), as published; nothing generated here.
- Licence: SIL OFL 1.1, `deploy/app/fonts/PlusJakartaSans-OFL.txt`.
- Coverage: Latin, Vietnamese, Greek; no Cyrillic, Arabic or CJK (the text fallbacks and libass's per-glyph fallback take those).
- libass sizes a face by its win ascent + descent (1.652 em here, Inter 1.21): at the same ASS FontSize its letters are smaller than Inter's. This only matters on the libass plain-text path (Arabic captions); `player.c` passes the em ratio (`emMil`) for the Outline shadow.

| Arquivo | Bytes | SHA-256 |
|---|---:|---|
| `PlusJakartaSans-Regular.ttf` | 128972 | `bd6276d4060e3b1ebc45047469e0bb86b08f301ba681cdf1ceb6245ea10478d2` |
| `PlusJakartaSans-Medium.ttf` | 129180 | `c77bab757d7402ec6d9341d5f7ddaafb2474e17026792697ba4624c7dc89caf7` |
| `PlusJakartaSans-Bold.ttf` | 128988 | `5f5342ef76862b5b5365d1dff1a667629dfa484e388dd602552f647219c3870f` |

## Fonte CJK embarcada (japonês e chinês)

A Inter não tem kana nem hanzi. `text.c` manda a linha para uma fonte de reserva quando falta qualquer caractere nela; na LG e no Mac a reserva vem do sistema, e no WASM da Samsung não existe fonte de sistema nenhuma. Por isso o pacote leva `DroidSansFallback-Subset.ttf`.

- Origem: Droid Sans Fallback 2.54, copyright Google 2006, Apache License 2.0 (o texto está em `DroidSansFallback-LICENSE.txt`). Foi lida de `/usr/share/fonts/DroidSansFallback.ttf` de uma LG C9.
- Modificada: subconjunto de 7.943 caracteres (ASCII, Latin-1, pontuação, kana, GB2312 nível 1, JIS X 0208 nível 1, Big5 de uso corrente e tudo o que as tabelas ja/zhcn/zhtw usam), sem hinting. Um subconjunto só dos textos da interface teria 0,34 MB; este tem 1,2 MB porque títulos e sinopses do TMDB em chinês ou japonês também aparecem com a interface em outro idioma.
- Negrito arabe (#335): `NotoNaskhArabic-Bold.ttf` inteiro (OFL, mesma licenca), usado pelo SDL_ttf e pelo libass quando presente; sem ele, arabe fica sem negrito sintetico.
- Regerar: `python3 tools/fonte-cjk.py /tmp/DroidSansFallback.ttf` (precisa de fontTools).
- Quem usa: só a reserva CJK, depois das fontes de sistema (`LG_Display_JP`, `DroidSansFallback`, `LG_Display-Regular`, `LG_Display_HK-Regular`; no Mac Hiragino/STHeiti). `tools/idiomas.py` confere que o que as tabelas ja/zh usam existe nela.
- Ver o que o WASM desenha, no Mac: `NUVIO_SEM_RESERVA_DE_SISTEMA=1 bash tests/idioma_shot.sh /tmp/x 27,28,29`.

| Arquivo | Bytes | SHA-256 |
|---|---:|---|
| `DroidSansFallback-Subset.ttf` | 1226652 | `7f4ff9c7ad1d4dd471e2f24ab27bc48b09d9dec0329a22b524f6664062eb7bc2` |

## Fonte árabe embarcada

Arabic UI prefers bundled **Noto Sans Arabic 2.009**, before TV system Naskh fonts. Both Regular and real Bold faces are subsetted; shaping/bidi still uses `src/bidi.c` presentation forms (#335, #205).

- Source: https://github.com/notofonts/noto-fonts/tree/main/hinted/ttf/NotoSansArabic (The Noto Project Authors, SIL OFL 1.1; `NotoSansArabic-OFL.txt`).
- Subsets keep Arabic U+0600–06FF, U+0750–077F, U+08A0–08FF, presentation forms U+FB50–FDFF/U+FE70–FEFF, spaces and available punctuation/digits. No hinting or layout tables; no HarfBuzz dependency.
- Regenerate: `python3 tools/fonte-arabe.py /path/NotoSansArabic-Regular.ttf /path/NotoSansArabic-Bold.ttf` (fontTools required).
- Naskh Regular/Bold remain for libass subtitles. The old Naskh subset remains a UI fallback and libass recovery asset for older installations; it is still used.
- Android copies `deploy/app/fonts/*`; webOS copies `deploy/app`; Tizen `.wgt` preloads `deploy/app/fonts@/app/fonts` (also split font data); `.tpk` copies `deploy/app/fonts` into `res/fonts`. All include both Sans faces and OFL without filename lists.
- Selection/real Bold regression: `bash tests/text_arabe_negrito.sh`. Arabic Home/Settings: `bash tests/arabe_ui_shot.sh /Volumes/ExternalSSD/tmp/rev/arabe-fonte-png/after`.
- Sans assets plus OFL add 165,033 bytes uncompressed. Android stores `.ttf` without compression (`androidResources.noCompress`); ZIP font entries plus compressed OFL add about 163,075 bytes before APK alignment/signing (estimate, not a rebuilt APK).

| Arquivo | Bytes | SHA-256 |
|---|---:|---|
| `NotoNaskhArabic-Subset.ttf` (fallback) | 90372 | `a43af24c9307d838d89593fc86342ab024973ffa0d7f71bac76849afe2ce5675` |

## Vazirmatn e Parastoo (persa, 21/12/2026)

Owner 21/12/2026: both added; Parastoo is the default face for Persian subtitles. A plain subtitle (SRT, or an ASS line whose font is missing) with at least 3 letters only Persian uses (پ چ ژ گ ک ی) draws its Arabic-script runs in Parastoo at 155 % (alef 0.384 of its win height); Arabic keeps Noto Naskh Arabic at 150 %. Both are also offered as subtitle and interface families; picking one in Subtitles > Style draws the Persian/Arabic runs in it.

- Source: the owner's upload (Google Fonts packages), static files. Parastoo 3.000, Vazirmatn 33.003. Regular (400), Medium (500), Bold (700); the other weights are not used by any setting.
- Licence: SIL OFL 1.1, `deploy/app/fonts/Parastoo-OFL.txt`, `deploy/app/fonts/Vazirmatn-OFL.txt`.
- Win ascent + descent: Parastoo 1.460 em (emMil 685), Vazirmatn 1.709 em (emMil 585). Vazirmatn has 213 Presentation Forms (the UI shaper's lam-alef, meem, seen); Parastoo has 3, so in the interface its Arabic lines fall back to the bundled Arabic face.

| Arquivo | Bytes | SHA-256 |
|---|---:|---|
| `Parastoo-Regular.ttf` | 109152 | `97bf943e5dc2e315130e95bef9c5d2c4933f76a0abc12d024fbd507c917c671c` |
| `Parastoo-Medium.ttf` | 109448 | `58359a7b9ca5cb9886b96a9fdb76cc678a1c35e2c81f7210ec30f8f8f7753846` |
| `Parastoo-Bold.ttf` | 108764 | `a91ece9932396a47ca691a5b36bffb40c5fc9c20cb8070cf6cdc07dbf93120b0` |
| `Vazirmatn-Regular.ttf` | 126728 | `443e920a022a89a93d4764a06e853342b9008fba880eb827d814160f1e459c05` |
| `Vazirmatn-Medium.ttf` | 126812 | `31941b2f52ac7c622a801d3a3ae0f87671bc3e185a4e926a2f0e1d070941ddd2` |
| `Vazirmatn-Bold.ttf` | 127420 | `214a28e6c3a8283e30c60cd17d31470709e2f85da6fb547dc29c56e524ea1046` |
