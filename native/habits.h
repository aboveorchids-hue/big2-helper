// Players of random habits: the hand-written kinds with their numbers shaken (how long one holds its 2s and As, when it takes
// someone for close to going out, how it weighs its plays). Trained against, and what the search takes the others for when
// their plays look more like it than like the network's. No C++ library here (WebAssembly).
#pragma once
#include "big2.h"
#ifdef __wasm__
extern "C" { double js_exp(double); double js_log(double); }
#define B2_EXP js_exp
#define B2_LOG js_log
#else
#include <math.h>
#define B2_EXP exp
#define B2_LOG log
#endif

// 只顯示最大牌's rule (engine.js ruleChoice): lead the smallest of the split's plays with the most cards; else the smallest
// play that beats the table without the rest of the hand taking more plays
static inline int keepSteps(u64 H) { return splitKey(countsKey(H), true).steps; }
static Combo ruleChoice(const Game& g, int p, const List& L) {
  const u64 H = g.hand[p]; Combo best = PASS(); bool have = false;
  #define B2_SMALLER(c) { if (!have || beats(best, c)) { best = c; have = true; } }
  if (g.last.type == T_PASS) {
    Combo P[14]; bool ok[14]; const int nP = splitPieces(H, splitHand(H), P); int most = 0;
    for (int i = 0; i < nP; i++) { ok[i] = false; for (int j = 0; j < L.n; j++) if (same(L.a[j], P[i])) { ok[i] = true; if (sizeOf(P[i]) > most) most = sizeOf(P[i]); break; } }
    for (int i = 0; i < nP; i++) if (ok[i] && sizeOf(P[i]) == most) B2_SMALLER(P[i]);
    if (!have) for (int j = 0; j < L.n; j++) B2_SMALLER(L.a[j]);
  } else if (L.n) {
    // (many choices of suits leave the same kind of hand: worked out once for each kind in a row)
    const int s0 = keepSteps(H); u64 lk = ~0ull; bool ls = false;
    for (int j = 0; j < L.n; j++) { const u64 k = countsKey(L.a[j].set); if (k != lk) { lk = k; ls = 1 + keepSteps(H & ~L.a[j].set) <= s0; } if (ls) B2_SMALLER(L.a[j]); }
  }
  #undef B2_SMALLER
  return best;
}
// a beginner: the smallest play that beats the table, its lowest card when it leads
static Combo greedyMove(const Game& g, int p, const List& L) {
  if (g.last.type == T_PASS) {
    const u64 lo = g.hand[p] & -g.hand[p]; int s = -1;
    for (int i = 0; i < L.n; i++) if (L.a[i].set & lo) { if (L.a[i].type == T_SINGLE) return L.a[i]; if (s < 0) s = i; }
    return L.a[s >= 0 ? s : 0];
  }
  int b = -1;
  for (int i = 0; i < L.n; i++) if (!isBomb(L.a[i].type) && (b < 0 || L.a[i].key < L.a[b].key)) b = i;
  return b < 0 ? PASS() : L.a[b];
}
// the game playing for someone who is away (自動代打): the smallest single it can, PASS on anything else
static Combo autoMove(const Game& g, const List& L) {
  if (g.last.type == T_PASS || g.last.type == T_SINGLE) for (int i = 0; i < L.n; i++) if (L.a[i].type == T_SINGLE) return L.a[i];
  return g.last.type == T_PASS && L.n ? L.a[0] : PASS();
}
enum { H_SMART, H_S, H_RULE, H_GREEDY, H_AUTO };
struct Habit { u8 kind; SmartParams sp; double w[NF]; };
static inline double bell(Rng& r) { double s = -6; for (int i = 0; i < 12; i++) s += r.uni(); return s; }   // (close to a normal deviate)
// (away: how often one is taken for someone the game plays for)
static void randomHabit(Rng& r, Habit& s, double away = 0) {
  if (away > 0 && r.uni() < away) { s.kind = H_AUTO; return; }
  const double u = r.uni();
  s.kind = u < 0.35 ? H_SMART : u < 0.75 ? H_S : u < 0.9 ? H_RULE : H_GREEDY;
  s.sp.hold2 = (i8)(1 + r.below(6)); s.sp.holdTop = (i8)(1 + r.below(7)); s.sp.dangerN = (i8)(1 + r.below(4));
  if (s.kind == H_S) { const double sd = 0.1 + 0.5 * r.uni(); for (int k = 0; k < NF; k++) s.w[k] = W0[k] * B2_EXP(sd * bell(r)) + 0.5 * sd * bell(r); }
}
// its play, L as from genLegal with more than one thing to do (see obvious)
static Combo habitChoice(const Game& g, int p, const List& L, const Habit& s) {
  return s.kind == H_SMART ? chooseSmart(g, p, L, s.sp) : s.kind == H_S ? chooseS(g, p, L, s.w) : s.kind == H_RULE ? ruleChoice(g, p, L) : s.kind == H_AUTO ? autoMove(g, L) : greedyMove(g, p, L);
}
static Combo habitMove(const Game& g, int p, List& L, const Habit& s) { genLegal(g, p, L); Combo o; if (obvious(g, p, L, o)) return o; return habitChoice(g, p, L, s); }
