// #293: tabela de nomes e canais do codec de audio.
#include "audioinfo.h"
#include <stdio.h>
#include <string.h>
static int falhas;
static void t(const char *c, int ch, int atmos, const char *quer) {
  char o[48];
  audioinfo_texto(c, ch, atmos, o, sizeof o);
  if (strcmp(o, quer)) { printf("FALHOU %s/%d/%d -> \"%s\" (queria \"%s\")\n", c ? c : "NULL", ch, atmos, o, quer); falhas++; }
}
int main(void) {
  t("A_EAC3", 6, 0, "E-AC-3 5.1");
  t("EAC3", 6, 1, "E-AC-3 5.1 Atmos");
  t("audio/eac3-joc", 6, 0, "E-AC-3 5.1 Atmos");
  t("audio/eac3", 8, 0, "E-AC-3 7.1");
  t("A_TRUEHD", 8, 1, "TrueHD 7.1 Atmos");
  t("audio/true-hd", 8, 0, "TrueHD 7.1");
  t("A_DTS/LOSSLESS", 6, 0, "DTS-HD MA 5.1");
  t("A_DTS/EXPRESS", 6, 0, "DTS-HD 5.1");
  t("A_DTS", 6, 0, "DTS 5.1");
  t("dts", 2, 0, "DTS 2.0");
  t("audio/vnd.dts.hd;profile=lbr", 6, 0, "DTS-HD 5.1");
  t("audio/vnd.dts.uhd;profile=p2", 8, 0, "DTS:X 7.1");
  t("A_AC3", 6, 0, "AC-3 5.1");
  t("ac3", 2, 0, "AC-3 2.0");
  t("A_AAC/MPEG4/LC", 2, 0, "AAC 2.0");
  t("audio/mp4a-latm", 6, 0, "AAC 5.1");
  t("A_OPUS", 6, 0, "Opus 5.1");
  t("opus", 2, 0, "Opus 2.0");
  t("A_FLAC", 2, 0, "FLAC 2.0");
  t("mp3", 2, 0, "MP3 2.0");
  t("pcm_s16le", 2, 0, "PCM 2.0");
  t("A_EAC3", 0, 0, "E-AC-3");
  t("A_EAC3", 13, 0, "E-AC-3");
  t("wmapro", 2, 0, "");
  t("", 6, 1, "");
  t(NULL, 6, 1, "");
  if (strcmp(audioinfo_canais(7), "6.1")) { puts("FALHOU 6.1"); falhas++; }
  { char p[6]; audioinfo_texto("A_EAC3", 6, 1, p, sizeof p); if (strlen(p) >= sizeof p) { puts("FALHOU truncar"); falhas++; } }
  // Commentary: the flag wins, and the name heuristic covers the files that
  // never set it (makeMKV writes a name; FlagCommentary 0x55AF is rare).
  {
    static const struct { const char *n; int f; int quer; } C[] = {
      // Seen in logs/NuvioTV002, all English.
      { "Commentary by Aron Warner/Vicky Jenson/Andrew A", 0, 1 },
      { "Commentary by director David Fincher", 0, 1 },
      { "Commentary with Director of Photography Roger A", 0, 1 },
      { "Audio Commentary", 0, 1 },
      { "Director's Commentary", 0, 1 },
      // Other languages, for files that name the track in their own language.
      { "Coment\xc3\xa1rio do diretor", 0, 1 },
      { "Comentario del director", 0, 1 },
      { "Kommentar des Regisseurs", 0, 1 },
      { "Commentaire du r\xc3\xa9" "alisateur", 0, 1 },
      { "Commento del regista", 0, 1 },
      { "Komentarz re\xc5\xbcysera", 0, 1 },
      // The flag alone, whatever the name says.
      { "English", 1, 1 },
      { "", 1, 1 },
      { "Japanese 5.1", 1, 1 },
      // NOT a commentary: names that merely contain a lookalike word.
      { "", 0, 0 },
      { "DTS:X 7.1", 0, 0 },
      { "English / E-AC-3 / 2.0 / AMZN", 0, 0 },
      { "Original DTS-ES Surround Mix", 0, 0 },
      { "2026 Surround Remix", 0, 0 },
      { "BTM DDP 7.1", 0, 0 },
      { "Dub, \xd0\x9d\xd0\xb5\xd0\xb2\xd0\xb0\xd1\x84\xd0\xb8\xd0\xbb\xd1\x8c\xd0\xbc/\xd0\x9a\xd0\xb8\xd0\xbd\xd0\xbe\xd0\xbf\xd0\xbe\xd0\xb8\xd1\x81\xd0\xba HD", 0, 0 },
      { "Commentaries", 0, 1 },
      { "Commented version", 0, 0 },
      { NULL, 0, 0 },
    };
    for (size_t i = 0; i < sizeof C / sizeof *C; i++) {
      int got = audioinfo_comentario(C[i].n, C[i].f);
      if (got != C[i].quer) {
        printf("FALHOU comentario(\"%s\", %d) -> %d (queria %d)\n", C[i].n ? C[i].n : "NULL", C[i].f, got, C[i].quer);
        falhas++;
      }
    }
  }
  puts(falhas ? "audioinfo: FALHOU" : "audioinfo: ok");
  return falhas != 0;
}
