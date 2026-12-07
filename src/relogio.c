#include "relogio.h"

#include <math.h>
#include <string.h>

// Mais do que isto de diferenca entre a amostra e a previsao e salto (seek,
// troca de fonte, retomada): o historico nao vale mais.
#define REL_SALTO     0.75
// A previsao nunca passa disto alem da ultima amostra: se o pipeline parou de
// mandar posicao (buffering), a legenda para logo depois dele.
#define REL_TETO      0.35
// Recuo tolerado sem acompanhar: as amostras oscilam dezenas de ms; andar
// para tras por isso faria o letreiro tremer. Mais que isto e salto de fato.
#define REL_RECUO     0.25

void relogio_zerar(Relogio *r) { memset(r, 0, sizeof *r); }

static double taxaDe(const Relogio *r) { return r->taxa > 0.0 ? r->taxa : 1.0; }

void relogio_taxa(Relogio *r, double taxa) {
  if (taxa <= 0.0) taxa = 1.0;
  if (taxa == taxaDe(r)) return;
  r->taxa = taxa;
  r->n = r->prox = 0;
}

static double maxOff(const Relogio *r) {
  int i; double m = r->off[0];
  for (i = 1; i < r->n; i++) if (r->off[i] > m) m = r->off[i];
  return m;
}

/* Carimbadas: a mediana dos deslocamentos (robusta a uma leitura fora da
 * curva e a posicao que anda em degraus). */
static double offCarimbo(const Relogio *r) {
  double v[RELOGIO_AMOSTRAS_C];
  int i, j, n = r->n;
  for (i = 0; i < n; i++) {
    double x = r->off[i];
    for (j = i; j > 0 && v[j - 1] > x; j--) v[j] = v[j - 1];
    v[j] = x;
  }
  return n % 2 ? v[n / 2] : (v[n / 2 - 1] + v[n / 2]) * 0.5;
}

static double offAtual(const Relogio *r) { return r->carimbo ? offCarimbo(r) : maxOff(r); }

/* SMOOTH OVER EXACT (owner 07/12/2026, .tpk: "now that every frame renders,
 * the judder is what's left; I'd rather have smoothness, picture sync fixes
 * the offset"). The median of the readings moves in steps of a few ms each
 * time the window turns over. On the frame grid each step can move a sign
 * change to the neighbouring screen refresh: the 3:2 rhythm breaks (a frame
 * held 1 or 4 refreshes) although the picture's does not. Now the offset the
 * clock uses drifts toward the median at most REL_SUAVE_SLEW s per s, so the
 * rhythm stays even; it snaps with few readings (start, after a jump: the
 * history was reset) or when the median is REL_SUAVE_SALTO away. */
#define REL_SUAVE_SLEW  0.004
#define REL_SUAVE_SALTO 0.060
#define REL_SUAVE_MIN   8
static double offSuave(Relogio *r, double agora) {
  double alvo = offCarimbo(r);
  if (!r->suaveOk || r->n < REL_SUAVE_MIN || agora < r->suaveT ||
      fabs(alvo - r->offSuave) > REL_SUAVE_SALTO) {
    r->offSuave = alvo;
  } else {
    double p = (agora - r->suaveT) * REL_SUAVE_SLEW;
    if (alvo > r->offSuave + p) r->offSuave += p;
    else if (alvo < r->offSuave - p) r->offSuave -= p;
    else r->offSuave = alvo;
  }
  r->suaveOk = 1; r->suaveT = agora;
  return r->offSuave;
}

/* Parada sem pausa: a posicao nao andou e o carimbo andou isto. */
#define REL_PARADO 0.25
/* Carimbadas: a previsao para depois disto alem da ultima leitura. */
#define REL_TETO_CARIMBO 1.0

/* SLOW READINGS (owner 07/12/2026, .tpk: "early, goes away, comes back" on a
 * slow pan, with any picture sync). A query of 600 ms has its reading
 * somewhere in those 600 ms; stamped in the middle it is up to 300 ms off,
 * and in the median it weighed as much as a 15 ms one. With the TV's query
 * times (log: avg ~70 ms, tail 600+) the clock wandered enough that the sign
 * sat on another video frame than the picture ~10-13 % of the time
 * (tests/relogio_lenta.sh). A reading whose half-query is over
 * REL_INC_BOA is left out while good ones keep coming (one in the last
 * REL_BOA_RECENTE s); with none, it counts, as before. */
#define REL_INC_BOA     0.020
#define REL_BOA_RECENTE 1.5

void relogio_amostra_carimbo(Relogio *r, double posSeg, double agora, double incerteza, int tocando) {
  r->carimbo = 1;
  if (tocando && r->tocando && r->n >= 4 && incerteza > REL_INC_BOA &&
      agora - r->ultBoa >= 0.0 && agora - r->ultBoa < REL_BOA_RECENTE) return;
  if (incerteza <= REL_INC_BOA) r->ultBoa = agora;
  if (!tocando) {
    r->tocando = 0; r->n = r->prox = 0;
    r->ultPos = posSeg; r->ultAgora = agora; r->temAmostra = 1;
    r->saida = posSeg;
    return;
  }
  if (!r->tocando) { r->tocando = 1; r->n = r->prox = 0; }
  if (r->temAmostra && posSeg == r->ultPos) {
    // Mesma posicao: so conta se o carimbo andou o bastante para ser parada.
    if (agora - r->ultAgora > REL_PARADO) { r->n = r->prox = 0; r->saida = posSeg; r->ultAgora = agora; }
    return;
  }
  { double off = posSeg - agora * taxaDe(r);
    if (r->n) {
      double atual = offCarimbo(r);
      if (fabs(off - atual) > REL_SALTO || (r->temAmostra && posSeg < r->ultPos - REL_RECUO)) {
        r->n = r->prox = 0;
        r->saida = posSeg;
      }
    }
    r->off[r->prox] = off;
    r->prox = (r->prox + 1) % RELOGIO_AMOSTRAS_C;
    if (r->n < RELOGIO_AMOSTRAS_C) r->n++; }
  r->ultPos = posSeg; r->ultAgora = agora; r->temAmostra = 1;
}

void relogio_amostra(Relogio *r, double posSeg, double agora, int tocando) {
  int nova = !r->temAmostra || posSeg != r->ultPos;
  if (r->carimbo && tocando) return;   // tocando, quem alimenta e relogio_amostra_carimbo

  if (!tocando) {
    // Pausado: a posicao e a do pipeline, sem previsao, e o historico cai —
    // ao voltar, o deslocamento e outro.
    r->tocando = 0; r->n = r->prox = 0;
    r->ultPos = posSeg; r->ultAgora = agora; r->temAmostra = 1;
    r->saida = posSeg;
    return;
  }
  if (!r->tocando) { r->tocando = 1; r->n = r->prox = 0; nova = 1; }
  if (!nova) return;
  { double off = posSeg - agora * taxaDe(r);
    if (r->n && (off - maxOff(r) > REL_SALTO || maxOff(r) - off > REL_SALTO)) {
      r->n = r->prox = 0;
      r->saida = posSeg;
    } else if (r->temAmostra && posSeg < r->ultPos - REL_RECUO) {
      r->n = r->prox = 0;
      r->saida = posSeg;
    }
    r->off[r->prox] = off;
    r->prox = (r->prox + 1) % RELOGIO_AMOSTRAS;
    if (r->n < RELOGIO_AMOSTRAS) r->n++; }
  r->ultPos = posSeg; r->ultAgora = agora; r->temAmostra = 1;
}

double relogio_ler(Relogio *r, double agora) {
  double v;
  if (!r->temAmostra) return 0.0;
  if (!r->tocando || !r->n) { r->saida = r->ultPos; return r->ultPos; }
  if (r->carimbo) v = agora * taxaDe(r) + offSuave(r, agora);
  else v = agora * taxaDe(r) + offAtual(r);
  // O teto e em tempo de RELOGIO: a 2x, 350 ms de relogio sao 700 ms de video.
  // Carimbadas: a leitura e de quando foi tirada (pode ter 600 ms ao chegar);
  // o teto conta do carimbo dela.
  if (r->carimbo) {
    double teto = r->ultPos + ((agora - r->ultAgora) < REL_TETO_CARIMBO ? (agora - r->ultAgora) : REL_TETO_CARIMBO) * taxaDe(r)
                  + REL_TETO * taxaDe(r) * 0.25;
    if (v > teto) v = teto;
  } else if (v > r->ultPos + REL_TETO * taxaDe(r)) v = r->ultPos + REL_TETO * taxaDe(r);
  if (v < r->ultPos - REL_RECUO) v = r->ultPos;
  // Monotonico entre saltos: um recuo pequeno (amostra que chegou adiantada
  // saiu da janela) segura o valor em vez de voltar.
  if (v < r->saida && r->saida - v < REL_RECUO) v = r->saida;
  r->saida = v;
  return v;
}
