// The hand-written players and the advice up to b37 in C++, the same as engine.js and test/match.js (same plays from the
// same seeds, checked by native/parity.sh): what the network is trained and measured against.
#pragma once
#include "big2.h"
#include <vector>
#include <algorithm>
#include <cmath>

// ---- b37's advice: deals drawn at random, every play played out on each, your next plays by small simulations ----
struct PassRec { int q; Combo last; };
struct PimcPol {
  int nDet = 200;                                   // deals for every play (when !adapt)
  bool adapt = false; double z = 2.5; int mn = 200, mx = 1500, batch = 100;
  int maxCand = 8; u32 seed = 1; bool ev = true; double winBonus = 0;
  int nest = 0, nestDeals = 12, nestCand = 4;       // your next `nest` plays by simulations of their own
  const std::vector<PassRec>* passes = nullptr; double passW = 1; int passMode = 1;
  bool noPass = false; const double* w = W0;
};
struct Stat { Combo card; int wins, n; double pts; bool out; };
struct PimcOut { Combo card, pref; std::vector<Stat> st; int deals; };

static bool couldBeat(u64 h, const Combo& last, int mode, List& L) {
  if (mode != 2) return beatableBy(last, h);
  L.n = 0;
  if (last.type == T_SINGLE) genSingles(h, L); else if (last.type == T_PAIR) genPairs(h, L);
  else if (last.type == T_STRAIGHT) genStraights(h, L, true, false); else if (last.type == T_FULL) genFulls(h, L);
  else return false;
  int steps = -1;
  for (int i = 0; i < L.n; i++) {
    if (!beats(L.a[i], last)) continue;
    if (steps < 0) steps = splitHand(h).steps;
    if (1 + splitHand(h & ~L.a[i].set).steps <= steps) return true;
  }
  return false;
}
static PimcOut choosePIMC(const Game& g, int p, const List& L, const PimcPol& pol);
// playing a simulated game out: seat p by the weighted player (its next `left` plays by simulations), the rest rule-based
static void playOutPimc(Game& x, int p, const PimcPol& pol, int left, Rng& rnd, List& L) {
  for (int k = 0; k < 400 && x.winner < 0; k++) {
    const int q = x.cur;
    if (q != p) { applyMove(x, playSmart(x, q, L)); continue; }
    genLegal(x, q, L);
    Combo o;
    if (obvious(x, q, L, o)) { applyMove(x, o); continue; }
    if (pol.nest && left > 0) {
      left--;
      PimcPol n; n.nDet = pol.nestDeals; n.maxCand = pol.nestCand; n.w = pol.w; n.seed = rnd.next(); n.ev = pol.ev;
      applyMove(x, choosePIMC(x, q, L, n).card);
    } else applyMove(x, chooseS(x, q, L, pol.w));
  }
}
static std::vector<Combo> pimcSetup(const Game& g, int p, const List& L, const PimcPol& pol, Combo& pref) {
  Combo C0[MAXC]; const u64 H = g.hand[p];
  int n = candidates(H, L, C0, MAXC - 1);
  std::vector<Combo> C(C0, C0 + n);
  if (g.last.type != T_PASS && !pol.noPass) C.push_back(PASS());
  if (C.size() == 1) { pref = C[0]; return C; }
  static thread_local List L2;
  pref = playS(g, p, L2, pol.w);
  if (pol.maxCand > 0 && (int)C.size() > pol.maxCand) {
    struct S { double v; int i; };
    std::vector<S> sc;
    for (int i = 0; i < (int)C.size(); i++) {
      double v;
      if (C[i].type == T_PASS) v = -1; else { Split s2 = splitHand(H & ~C[i].set); v = -(double)s2.steps * 1000 - s2.weak; }
      if (same(C[i], pref)) v = 1e9;
      sc.push_back({v, i});
    }
    std::stable_sort(sc.begin(), sc.end(), [](const S& a, const S& b) { return a.v > b.v; });
    std::vector<Combo> K; bool hasPass = false;
    for (int i = 0; i < pol.maxCand; i++) { K.push_back(C[sc[i].i]); if (C[sc[i].i].type == T_PASS) hasPass = true; }
    if (g.last.type != T_PASS && !hasPass) K.push_back(PASS());
    const u64 U0 = ALL52 & ~H & ~g.played;
    Combo P[14]; int nP = splitPieces(H, splitHand(H), P); u64 boss = 0;
    for (int i = 0; i < nP; i++) if (!beatableBy(P[i], U0)) boss |= P[i].set;
    auto keepsBoss = [&](const Combo& c) { return c.type != T_PASS && beatableBy(c, U0) && !(c.set & boss); };
    bool any = false; for (auto& c : K) if (keepsBoss(c)) any = true;
    if (!any) for (int i = pol.maxCand; i < (int)sc.size(); i++) if (keepsBoss(C[sc[i].i])) { K.push_back(C[sc[i].i]); break; }
    C = K;
  }
  return C;
}
static PimcOut choosePIMC(const Game& g, int p, const List& L, const PimcPol& pol) {
  PimcOut R; R.deals = 0;
  std::vector<Combo> C = pimcSetup(g, p, L, pol, R.pref);
  const int nC = (int)C.size();
  if (nC == 1) { R.card = C[0]; R.st.push_back({C[0], 0, 0, 0, false}); return R; }
  std::vector<int> wins(nC, 0), n(nC, 0); std::vector<double> pts(nC, 0); std::vector<char> alive(nC, 1);
  Rng rnd(pol.seed);
  u8 unseen[52]; int nu = 0; for (u64 x = ALL52 & ~g.hand[p] & ~g.played; x; x &= x - 1) unseen[nu++] = (u8)lowBit(x);
  int cn[4]; for (int q = 0; q < 4; q++) cn[q] = cnt(g, q);
  const bool PS = pol.passes && !pol.passes->empty() && pol.passW < 1;
  const int nMax = pol.adapt ? pol.mx : pol.nDet;
  std::vector<std::vector<float>> V; if (pol.adapt) V.assign(nC, std::vector<float>(nMax, 0));
  const double X = pol.ev ? pol.winBonus : 0;
  auto mean = [&](int i) { return (pol.ev ? pts[i] + X * wins[i] : (double)wins[i]) / std::max(1, n[i]); };
  static thread_local std::vector<List*> pool; List* W; if (pool.empty()) W = new List; else { W = pool.back(); pool.pop_back(); }
  for (int d = 0; d < nMax; d++) {
    Game base = g;
    for (int tries = 0; tries < 30; tries++) {
      u8 deck[52]; for (int i = 0; i < nu; i++) deck[i] = unseen[i];
      for (int i = nu - 1; i > 0; i--) { int j = rnd.below(i + 1); u8 t = deck[i]; deck[i] = deck[j]; deck[j] = t; }
      int k = 0;
      for (int q = 0; q < 4; q++) if (q != p) { u64 h = 0; for (int i = 0; i < cn[q]; i++) h |= 1ull << deck[k++]; base.hand[q] = h; }
      if (!PS) break;
      double w = 1;
      for (auto& x : *pol.passes) if (cn[x.q] && couldBeat(base.hand[x.q], x.last, pol.passMode, *W)) w *= pol.passW;
      if (w >= 1 || rnd.next() / 4294967296.0 < w) break;
    }
    for (int i = 0; i < nC; i++) {
      if (!alive[i]) continue;
      Game x = base;
      applyMove(x, C[i]);
      playOutPimc(x, p, pol, pol.nest, rnd, *W);
      const int w = x.winner == p ? 1 : 0; const double s = pointsFor(x, p);
      wins[i] += w; pts[i] += s;
      if (pol.adapt) V[i][n[i]] = (float)(pol.ev ? s + X * w : w);
      n[i]++;
    }
    if (pol.adapt && (d + 1) % pol.batch == 0 && d + 1 >= pol.mn) {
      int b = -1, na = 0;
      for (int i = 0; i < nC; i++) if (alive[i] && (b < 0 || mean(i) > mean(b))) b = i;
      for (int i = 0; i < nC; i++) {
        if (!alive[i] || i == b) continue;
        const int m = n[i]; double s1 = 0, s2 = 0;
        for (int j = 0; j < m; j++) { const double dd = (double)V[b][j] - (double)V[i][j]; s1 += dd; s2 += dd * dd; }
        const double md = s1 / m, se = std::sqrt(std::max(1e-12, s2 / m - md * md) / m);
        if (md > pol.z * se) alive[i] = 0;
      }
      for (int i = 0; i < nC; i++) na += alive[i];
      if (na == 1) break;
    }
  }
  pool.push_back(W);
  int bi = -1;
  for (int i = 0; i < nC; i++) if (alive[i] && (bi < 0 || mean(i) > mean(bi))) bi = i;
  for (int i = 0; i < nC; i++) if (alive[i] && mean(i) == mean(bi) && same(C[i], R.pref)) { bi = i; break; }
  R.card = C[bi];
  for (int i = 0; i < nC; i++) { R.st.push_back({C[i], wins[i], n[i], pts[i] / std::max(1, n[i]), !alive[i]}); R.deals = std::max(R.deals, n[i]); }
  return R;
}
// 神幣優先's last step: a play that splits something up gives way to one that does not within `close` points
static int keepSteps(u64 H) { return splitKey(countsKey(H), true).steps; }
static bool keepsWhole(u64 H, const Combo& c) { return c.type == T_PASS || 1 + keepSteps(H & ~c.set) <= keepSteps(H); }
static Combo preferKeep(u64 H, const std::vector<Stat>& st, const Combo& card, double close) {
  if (keepsWhole(H, card)) return card;
  double top = -1e18; bool found = false;
  for (auto& x : st) if (same(x.card, card)) { top = x.pts; found = true; break; }
  if (!found) return card;
  const Stat* b = nullptr;
  for (auto& x : st) if (x.n > 0 && keepsWhole(H, x.card) && x.pts >= top - close) if (!b || x.pts > b->pts) b = &x;
  return b ? b->card : card;
}

// ---- 只顯示最大牌's rule: lead the smallest of the split's plays with the most cards; else the smallest play that beats
// the table without the rest of the hand taking more plays ----
static Combo ruleChoice(const Game& g, int p, const List& L) {
  const u64 H = g.hand[p]; Combo best = PASS(); bool have = false;
  auto smaller = [&](const Combo& c) { if (!have || beats(best, c)) { best = c; have = true; } };
  if (g.last.type == T_PASS) {
    Combo P[14]; int nP = splitPieces(H, splitHand(H), P), most = 0;
    std::vector<Combo> ok;
    for (int i = 0; i < nP; i++) for (int j = 0; j < L.n; j++) if (same(L.a[j], P[i])) { ok.push_back(P[i]); most = std::max(most, sizeOf(P[i])); break; }
    for (auto& c : ok) if (sizeOf(c) == most) smaller(c);
    if (!have) for (int j = 0; j < L.n; j++) smaller(L.a[j]);
  } else {
    const int s0 = keepSteps(H);
    for (int j = 0; j < L.n; j++) if (1 + keepSteps(H & ~L.a[j].set) <= s0) smaller(L.a[j]);
  }
  return best;
}

// ---- the opponents of test/match.js, and more kinds ----
// smart, s, mix, noisy, greedy, pimc: as there. rule: ruleChoice. auto: the game playing for an absent player (代打: the
// smallest single it can, PASS on anything else). style: a player of random habits (see below), new for each deal.
enum { O_SMART, O_S, O_MIX, O_NOISY, O_GREEDY, O_PIMC, O_RULE, O_AUTO, O_STYLE, O_NN, O_N };
static const char* ONAME[O_N] = {"smart", "s", "mix", "noisy", "greedy", "pimc", "rule", "auto", "style", "nn"};
// style: one of the kinds above with its numbers shaken: how long it holds 2s and As, when it takes someone for close to
// going out, how it weighs its plays, how often it plays one of its next best choices instead, or passes for no reason
struct Style { int kind = O_SMART; SmartParams sp = SMART0; double w[NF]; double slip = 0, lazy = 0; };
static inline double gauss(Rng& r) { double u = (r.next() + 1.0) / 4294967297.0, v = r.uni(); return std::sqrt(-2 * std::log(u)) * std::cos(6.283185307179586 * v); }
static Style randomStyle(Rng& r) {
  Style s; const double u = r.uni();
  s.kind = u < 0.35 ? O_SMART : u < 0.75 ? O_S : u < 0.9 ? O_RULE : O_GREEDY;
  s.sp.hold2 = (i8)(1 + r.below(6)); s.sp.holdTop = (i8)(1 + r.below(7)); s.sp.dangerN = (i8)(1 + r.below(4));
  const double sd = 0.1 + 0.5 * r.uni();
  for (int k = 0; k < NF; k++) s.w[k] = W0[k] * std::exp(sd * gauss(r)) + 0.5 * sd * gauss(r);
  s.slip = r.uni() < 0.5 ? 0 : 0.3 * r.uni(); s.lazy = r.uni() < 0.6 ? 0 : 0.2 * r.uni();
  return s;
}
struct Opp { int kind; Rng r{1}; Style st; };
static Opp makeOpp(int kind, int seat, u64 dealSeed) {
  Opp o; o.r = Rng((u32)(dealSeed * 7919 + (u64)seat * 104729)); o.kind = kind;
  if (kind == O_MIX) o.kind = o.r.below(2) ? O_S : O_SMART;
  if (kind == O_STYLE) o.st = randomStyle(o.r);
  return o;
}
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
static Combo topS(const Game& g, int p, const List& L, const double* w, int rank) {   // the weighted player's rank-th best (0: best)
  Combo C[MAXC]; const u64 H = g.hand[p]; int n = candidates(H, L, C, MAXC - 1);
  if (g.last.type != T_PASS) C[n++] = PASS();
  const u64 U = ALL52 & ~H & ~g.played; const int steps0 = splitHand(H).steps;
  std::vector<std::pair<double, int>> sc; for (int i = 0; i < n; i++) sc.push_back({scoreS(g, p, C[i], steps0, U, w), i});
  std::stable_sort(sc.begin(), sc.end(), [](const std::pair<double, int>& a, const std::pair<double, int>& b) { return a.first > b.first; });
  return C[sc[std::min(rank, n - 1)].second];
}
static Combo oppMove(const Game& g, int p, Opp& o, List& L) {
  genLegal(g, p, L);
  if (!L.n) return PASS();
  const int nH = cnt(g, p);
  for (int i = 0; i < L.n; i++) if (sizeOf(L.a[i]) == nH) return L.a[i];
  const bool lead = g.last.type == T_PASS;
  if (o.kind == O_NOISY) {
    int n; { Combo C[MAXC]; n = candidates(g.hand[p], L, C, MAXC - 1) + (lead ? 0 : 1); }
    if (o.r.below(4) == 0 && n > 1) return topS(g, p, L, W0, o.r.below(std::min(3, n)));
    return topS(g, p, L, W0, 0);
  }
  if (o.kind == O_GREEDY) return greedyMove(g, p, L);
  if (o.kind == O_AUTO) {
    if (!lead && g.last.type != T_SINGLE) return PASS();
    for (int i = 0; i < L.n; i++) if (L.a[i].type == T_SINGLE) return L.a[i];
    return lead ? L.a[0] : PASS();
  }
  if (o.kind == O_STYLE) {
    const Style& s = o.st;
    if (lead && L.n == 1) return L.a[0];
    if (!lead && s.lazy > 0 && o.r.uni() < s.lazy) return PASS();
    if (s.slip > 0 && o.r.uni() < s.slip) return topS(g, p, L, s.w, 1 + (int)o.r.below(2));
    if (s.kind == O_SMART) return chooseSmart(g, p, L, s.sp);
    if (s.kind == O_S) return chooseS(g, p, L, s.w);
    if (s.kind == O_RULE) return ruleChoice(g, p, L);
    return greedyMove(g, p, L);
  }
  if (lead && L.n == 1) return L.a[0];
  if (o.kind == O_SMART) return chooseSmart(g, p, L);
  if (o.kind == O_S) return chooseS(g, p, L, W0);
  if (o.kind == O_RULE) return ruleChoice(g, p, L);
  if (o.kind == O_PIMC) { PimcPol n; n.nDet = 60; n.maxCand = 6; n.seed = o.r.next(); return choosePIMC(g, p, L, n).card; }
  return L.a[0];
}
