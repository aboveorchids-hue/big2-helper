// The advice on top of the network: each play you could make is played out to the end many times, everyone playing as the
// network would, on hands for the others that fit what they have done so far; the play with the best average wins.
//
// The others' hands: drawn so that a hand is as likely as the network makes the plays and passes that seat has made with
// it (its other choices then were known too). Drawn by Markov chain: cards are exchanged between two seats, or kept as
// they were, by how much better or worse the new hands explain everything seen.
// No C++ library here (WebAssembly).
#pragma once
#include "net.h"

#ifdef __wasm__
extern "C" { double js_exp(double); double js_log(double); }
#define B2_EXP js_exp
#define B2_LOG js_log
#else
#include <math.h>
#define B2_EXP exp
#define B2_LOG log
#endif

// the network's own play for seat p (its best, or with temp > 0 one of the near best at random)
struct Scratch { Combo C[MAXC]; float out[2 * MAXC]; };
static Combo netMove(const Net& N, const Game& g, int p, Scratch& w, Rng& r, double temp) {
  int n = fastCands(g, p, w.C); Combo o;
  if (obviousC(g, p, w.C, n, o)) return o;
  if (g.last.type != T_PASS) w.C[n++] = PASS();
  if (n == 1) return w.C[0];
  netPlays(N, g, p, w.C, n, w.out);
  int b = 0; for (int i = 1; i < n; i++) if (w.out[2 * i] > w.out[2 * b]) b = i;
  if (temp <= 0) return w.C[b];
  double t = 0; double e[MAXC]; for (int i = 0; i < n; i++) t += e[i] = B2_EXP((w.out[2 * i] - w.out[2 * b]) / temp);
  double x = r.uni() * t; for (int i = 0; i < n; i++) { x -= e[i]; if (x <= 0) return w.C[i]; }
  return w.C[b];
}

struct SearchOpt {
  double temp = 2.0;      // how much worse (points) a play may look and still be likely, when reading the others' plays
  double slip = 0.15;     // the chance of a play for no reason the network can see
  double beta = 1.0;      // how far to trust what their plays say (0: not at all, every deal as likely)
  double oppTemp = 0;     // the others' plays in the simulated games: the network's best (0) or one of the near best
  int chains = 8, burn = 60, thin = 8;
};
#define MAXH 120
struct Seen { Game g; Combo m; u64 later; };   // the position someone else played in, what they played, their cards played from then on
struct Search {
  Net N; SearchOpt o; Game g; int me;
  int nh; Seen h[MAXH];
  int nc; u64 ch[32][4]; double lw[32][4]; int at; bool ready;
  Scratch w; Rng r{1};
  long evals;
};

// how well hand H (now) for seat q explains its plays so far
static double explain(Search& S, int q, u64 H) {
  double s = 0;
  for (int k = 0; k < S.nh; k++) {
    if (S.h[k].g.cur != q) continue;
    Game& t = S.h[k].g; const Combo& m = S.h[k].m;
    const u64 keep = t.hand[q]; t.hand[q] = H | S.h[k].later;
    int n = fastCands(t, q, S.w.C); double p; Combo ob;
    if (obviousC(t, q, S.w.C, n, ob)) p = !n || (ob.type == m.type && countsKey(ob.set) == countsKey(m.set)) ? 1 : 0, n = n ? n : 1;
    else {
      if (t.last.type != T_PASS) S.w.C[n++] = PASS();
      if (n == 1) p = 1;
      else {
        netPlays(S.N, t, q, S.w.C, n, S.w.out); S.evals += n;
        const u64 mk = countsKey(m.set); int at = -1; double b = -1e9, z = 0;
        for (int i = 0; i < n; i++) { if (S.w.out[2 * i] > b) b = S.w.out[2 * i]; if (S.w.C[i].type == m.type && countsKey(S.w.C[i].set) == mk) at = i; }
        for (int i = 0; i < n; i++) z += B2_EXP((S.w.out[2 * i] - b) / S.o.temp);
        p = at < 0 ? 0 : B2_EXP((S.w.out[2 * at] - b) / S.o.temp) / z;
      }
    }
    t.hand[q] = keep;
    s += B2_LOG((1 - S.o.slip) * p + S.o.slip / (n < 2 ? 2 : n));
  }
  return s * S.o.beta;
}
static void randomDeal(Search& S, u64* hands) {
  u8 d[52]; int n = 0; for (u64 x = ALL52 & ~S.g.hand[S.me] & ~S.g.played; x; x &= x - 1) d[n++] = (u8)lowBit(x);
  for (int i = n - 1; i > 0; i--) { const int j = S.r.below(i + 1); const u8 t = d[i]; d[i] = d[j]; d[j] = t; }
  int k = 0; for (int q = 0; q < 4; q++) { if (q == S.me) { hands[q] = S.g.hand[q]; continue; } hands[q] = 0; for (int i = cnt(S.g, q); i > 0 && k < n; i--) hands[q] |= 1ull << d[k++]; }
}
// one step of a chain: 1 to 3 cards exchanged between two of the others
static void chainStep(Search& S, int c) {
  u64* H = S.ch[c];
  int a = (S.me + 1 + S.r.below(3)) & 3, b = (S.me + 1 + S.r.below(3)) & 3;
  if (a == b || !H[a] || !H[b]) return;
  const int u = S.r.below(10); int k = u < 6 ? 1 : u < 9 ? 2 : 3;
  if (k > pc64(H[a])) k = pc64(H[a]); if (k > pc64(H[b])) k = pc64(H[b]);
  u64 xa = 0, xb = 0;
  for (int i = 0; i < k; i++) {
    u64 t = H[a] & ~xa; for (int j = S.r.below(pc64(t)); j > 0; j--) t &= t - 1; xa |= t & -t;
    t = H[b] & ~xb; for (int j = S.r.below(pc64(t)); j > 0; j--) t &= t - 1; xb |= t & -t;
  }
  const u64 na = (H[a] & ~xa) | xb, nb = (H[b] & ~xb) | xa;
  const double la = explain(S, a, na), old = S.lw[c][a] + S.lw[c][b];
  // (the chance to take it drawn first, so a hopeless first hand saves working out the second)
  const double lu = B2_LOG((S.r.next() + 1.0) / 4294967297.0);
  if (la - old < lu) return;   // (the second is at most 0)
  const double lb = explain(S, b, nb);
  if (la + lb - old < lu) return;
  H[a] = na; H[b] = nb; S.lw[c][a] = la; S.lw[c][b] = lb;
}
static void searchInit(Search& S, u32 seed) { S.r = Rng(seed); S.nc = S.o.chains > 32 ? 32 : S.o.chains; S.at = 0; S.ready = false; S.evals = 0; }
static void searchBurn(Search& S) {
  int any = 0; for (int k = 0; k < S.nh; k++) any++;
  for (int c = 0; c < S.nc; c++) {
    randomDeal(S, S.ch[c]);
    if (S.o.beta > 0 && any) { for (int q = 0; q < 4; q++) S.lw[c][q] = q == S.me ? 0 : explain(S, q, S.ch[c][q]); for (int i = 0; i < S.o.burn; i++) chainStep(S, c); }
  }
  S.ready = true;
}
// the next deal of the others' cards
static void nextDeal(Search& S, Game& x) {
  x = S.g;
  if (S.o.beta <= 0 || !S.nh) { u64 h[4]; randomDeal(S, h); for (int q = 0; q < 4; q++) x.hand[q] = h[q]; return; }
  if (!S.ready) searchBurn(S);
  const int c = S.at; S.at = (S.at + 1) % S.nc;
  for (int i = 0; i < S.o.thin; i++) chainStep(S, c);
  for (int q = 0; q < 4; q++) x.hand[q] = S.ch[c][q];
}
static void playOutNet(Search& S, Game& x) {
  for (int k = 0; k < 400 && x.winner < 0; k++) applyMove(x, netMove(S.N, x, x.cur, S.w, S.r, x.cur == S.me ? 0 : S.o.oppTemp));
}
