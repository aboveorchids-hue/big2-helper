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
enum { H_SMART, H_S, H_RULE, H_GREEDY, H_AUTO, H_SAVER, H_BULLY, H_FIT };
struct Habit { u8 kind; SmartParams sp; double w[NF], q; };   // (q: H_FIT only)
#ifdef B2_TEST
static thread_local bool g_known = false;
#endif
static inline double bell(Rng& r) { double s = -6; for (int i = 0; i < 12; i++) s += r.uni(); return s; }   // (close to a normal deviate)
// H_FIT: someone who weighs what the weighted player looks at (featS) and what the network thinks of a play (q for every 2
// points), and mostly plays what comes out best: the chance of a play goes up by e for every 1 more. The weights can be
// learned from what someone has played (search.h searchLearn), whatever kind of player it is. FIT_T, FIT_P: how they are
// spread over the kinds of player above and the network, fitted to each (the mean; the inverse of the covariance, lower half).
#define ND (NF + 1)
static const float FIT_T[ND] = {-1.262, -2.771, -0.932, -1.629, 0.483, -2.823, 0.435, -0.75, -1.237, -1.973, -0.649, -1.159, -0.353, 0.777, -1.019, 0.367, 1.369, 0.304, -0.007, 0.649, 0.387};
static const float FIT_P[ND * (ND + 1) / 2] = {
  1.711,
  -0.071, 0.575,
  0.227, -0.166, 1.876,
  -0.374, -0.042, 0.072, 0.724,
  0.079, 0.492, 0.364, -0.166, 2.335,
  -0.498, 0.078, -0.22, -0.186, 0.105, 0.536,
  -0.132, -0.254, 0.476, 0.044, -0.24, 0.025, 1.274,
  -0.178, -0.43, -0.408, -0.161, 0.078, 0.173, -0.106, 2.156,
  -0.062, -0.034, -0.103, -0.053, -0.072, -0.024, 0.103, 0.053, 0.603,
  -0.003, 0.06, -0.028, 0.069, -0.129, -0.056, -0.029, -0.293, -0.084, 0.516,
  0.076, -0.045, -0.077, 0.031, -0.099, 0.02, -0.083, -0.073, 0.008, -0.168, 0.962,
  0.094, -0.063, 0.094, 0.111, -0.228, -0.094, 0.118, -0.083, 0.104, -0.244, 0.047, 1.151,
  0.088, -0.122, -0.093, 0.006, 0.039, -0.001, -0.025, 0.14, 0.125, -0.034, 0.028, -0.271, 1.815,
  -0.146, 0.038, 0.215, -0.041, 0.111, 0.04, -0.135, -0.005, 0.05, 0.297, 0.14, 0.118, 0.01, 1.227,
  0.195, -0.114, -0.081, -0.011, 0.156, 0.014, 0.075, 0.138, -0.054, -0.201, 0.221, 0.042, 0.036, 0, 0.889,
  -0.368, 0.039, -0.021, 0.364, 0.314, 0.095, -0.132, 0.192, 0.061, -0.118, -0.019, -0.146, 0.029, 0.006, 0.104, 0.973,
  0.074, 0.119, 0.031, -0.001, 0.35, -0.141, -0.116, -0.004, 0.145, -0.026, -0.079, 0.028, 0.189, -0.005, 0.027, 0.034, 0.58,
  0.197, -0.006, 0.11, -0.167, -0.218, -0.053, -0.239, -0.155, 0.007, -0.07, -0.019, -0.153, -0.13, 0.004, -0.027, 0.368, -0.244, 1.035,
  0.02, 0.164, -0.274, 0.038, -0.084, -0.136, -0.327, 0.204, -0.169, -0.026, 0.116, 0.088, -0.129, 0.196, 0.082, -0.056, -0.136, 0.247, 1.165,
  0.013, 0.101, 0.061, -0.018, -0.132, -0.001, 0.104, 0.037, 0.024, -0.037, -0.082, 0.171, -0.08, 0.162, 0.039, 0.036, -0.019, -0.011, -0.047, 0.732,
  -0.156, -0.214, -0.047, -0.118, 0.042, -0.241, 0.123, 0.264, -0.03, -0.115, -0.207, -0.178, 0.139, 0.092, -0.059, 0.131, 0.335, 0.173, -0.139, 0.154, 3.121};
// two more ways people play. saver: gets rid of its low cards one by one, keeps its high ones (rank sp.holdTop up) until it
// has sp.hold2 cards or someone has sp.dangerN, its 2s longer still. bully: takes the lead whenever it has something nobody
// can beat and five cards to follow it with, leads its longest and strongest plays first, and otherwise beats with whatever
// is loose.
static Combo peopleMove(const Game& g, int p, const List& L, const Habit& s) {
  const bool saver = s.kind == H_SAVER;
  const u64 H = g.hand[p], U = ALL52 & ~H & ~g.played; const int mine = cnt(g, p), low = minOpp(g, p); Combo P[14]; const int nP = splitPieces(H, splitHand(H), P);
  int b = -1; double bv = 1e9;
  #define B2_RANK(c) ((c).type == T_SINGLE || (c).type == T_PAIR ? (c).key >> 2 : (c).type == T_FULL || (c).type == T_QUADS ? (c).key : WINTOP[(c).key >> 2])
  if (g.last.type == T_PASS) {
    const int top = dingDa(g, p) ? highBit(H) : -1;
    for (int i = 0; i < nP; i++) {
      if ((g.first && !(P[i].set & 1)) || (top >= 0 && P[i].type == T_SINGLE && P[i].key != top)) continue;   // (the opening play has the ♣3; the next one's last card: 頂大)
      const int r = B2_RANK(P[i]), n = sizeOf(P[i]); double v;
      if (saver) v = low <= 2 ? (n == 1 ? 40 - r : 10 - n) : r + (n == 5 ? 6 : n == 2 ? 0.5 : 0) + (r >= s.sp.holdTop ? 20 : 0);
      else v = -10.0 * n - (low <= 3 || n == 5 ? r : -r);
      if (v < bv) { bv = v; b = i; }
    }
    return b >= 0 ? P[b] : L.a[0];
  }
  const bool hurry = low <= s.sp.dangerN || mine <= s.sp.hold2; int five = 0; for (int i = 0; i < nP; i++) if (sizeOf(P[i]) == 5) five++;
  const int steps = splitHand(H).steps;
  for (int i = 0; i < L.n; i++) {
    const Combo& c = L.a[i]; const bool bomb = c.type != g.last.type; const int r = B2_RANK(c); double v;
    if (bomb && low > (saver ? 3 : 4)) continue;
    if (saver && ((r >= s.sp.holdTop && !hurry) || (r == 12 && low > 3 && mine > 4))) continue;
    const bool loose = 1 + splitHand(H & ~c.set).steps <= steps;
    if (saver) { if (!loose && low > 2) continue; v = c.key + (bomb ? 1000 : 0) + (loose ? 0 : 500); }
    else { const bool boss = !beatableBy(c, U); if (!loose && !(boss && five) && low > 2) continue; v = c.key + (boss && five ? -100 : 0) + (bomb ? 1000 : 0) + (loose ? 0 : 50); }
    if (low <= 1) v = -(double)c.key + (bomb ? 1000 : 0);
    if (v < bv) { bv = v; b = i; }
  }
  #undef B2_RANK
  return b < 0 ? PASS() : L.a[b];
}
// (away: how often one is taken for someone the game plays for)
static void randomHabit(Rng& r, Habit& s, double away = 0) {
  if (away > 0 && r.uni() < away) { s.kind = H_AUTO; return; }
  double u = r.uni();
  #ifdef B2_TEST
  if (g_known) u *= 0.84;   // (tests: as if the last two kinds had never been thought of)
  #endif
  s.kind = u < 0.3 ? H_SMART : u < 0.64 ? H_S : u < 0.76 ? H_RULE : u < 0.84 ? H_GREEDY : u < 0.93 ? H_SAVER : H_BULLY;
  s.sp.hold2 = (i8)(1 + r.below(6)); s.sp.holdTop = (i8)(1 + r.below(7)); s.sp.dangerN = (i8)(1 + r.below(4));
  if (s.kind == H_SAVER || s.kind == H_BULLY) { s.sp.hold2 = (i8)(2 + r.below(7)); s.sp.holdTop = (i8)(7 + r.below(6)); s.sp.dangerN = (i8)(1 + r.below(5)); }
  if (s.kind == H_S) { const double sd = 0.1 + 0.5 * r.uni(); for (int k = 0; k < NF; k++) s.w[k] = W0[k] * B2_EXP(sd * bell(r)) + 0.5 * sd * bell(r); }
}
// its play, L as from genLegal with more than one thing to do (see obvious)
static Combo habitChoice(const Game& g, int p, const List& L, const Habit& s) {
  return s.kind == H_SMART ? chooseSmart(g, p, L, s.sp) : s.kind == H_S ? chooseS(g, p, L, s.w) : s.kind == H_RULE ? ruleChoice(g, p, L) : s.kind == H_AUTO ? autoMove(g, L) : s.kind == H_GREEDY ? greedyMove(g, p, L) : peopleMove(g, p, L, s);
}
static Combo habitMove(const Game& g, int p, List& L, const Habit& s) { genLegal(g, p, L); Combo o; if (obvious(g, p, L, o)) return o; return habitChoice(g, p, L, s); }
