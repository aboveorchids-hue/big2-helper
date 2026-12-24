// The advice on top of the network: each play you could make is played out to the end many times, everyone playing as the
// network would, on hands for the others that fit what they have done so far; the play with the best average wins.
//
// The others' hands: drawn so that a hand is as likely as the network makes the plays and passes that seat has made with
// it (its other choices then were known too). Drawn by Markov chain: cards are exchanged between two seats, or kept as
// they were, by how much better or worse the new hands explain everything seen. What kind of player each of them is goes
// the same way: the network's equal, or one of the hand-written kinds with its own habits (habits.h).
// No C++ library here (WebAssembly).
#pragma once
#include "net.h"
#include "habits.h"

// the network's own play for seat p (its best, or with temp > 0 one of the near best at random)
struct Scratch { Combo C[MAXC]; float out[2 * MAXC]; };
// what a play is worth for an aim (see SearchOpt), from the network's two results
static inline double worth(const float* out, int ev, double bonus) { return !ev ? out[1] : bonus ? out[0] + bonus / (1 + B2_EXP(-(double)out[1])) : out[0]; }
static Combo netMove(const Net& N, const Game& g, int p, Scratch& w, Rng& r, double temp, int ev = 1, double bonus = 0, const float* off = 0) {
  int n = fastCands(g, p, w.C); Combo o;
  if (obviousC(g, p, w.C, n, o)) return o;
  if (g.last.type != T_PASS) w.C[n++] = PASS();
  if (n == 1) return w.C[0];
  netPlays(N, g, p, w.C, n, w.out, off);
  int b = 0;
  if (!ev || bonus) { double v = worth(w.out, ev, bonus); for (int i = 1; i < n; i++) { const double x = worth(w.out + 2 * i, ev, bonus); if (x > v) { v = x; b = i; } } return w.C[b]; }
  for (int i = 1; i < n; i++) if (w.out[2 * i] > w.out[2 * b]) b = i;
  if (temp <= 0) return w.C[b];
  double t = 0; double e[MAXC]; for (int i = 0; i < n; i++) t += e[i] = B2_EXP((w.out[2 * i] - w.out[2 * b]) / temp);
  double x = r.uni() * t; for (int i = 0; i < n; i++) { x -= e[i]; if (x <= 0) return w.C[i]; }
  return w.C[b];
}

// m with the suits the network likes best
static Combo bestSuits(const Net& N, const Game& g, int p, const Combo& m, float* val = 0, const float* off = 0) {
  Combo V[MAXV]; float o[2 * MAXV]; const int n = suitChoices(g, p, m, V);
  if (n < 2) return m;
  netPlays(N, g, p, V, n, o, off); int b = 0; for (int i = 1; i < n; i++) if (o[2 * i] > o[2 * b]) b = i;
  if (val) *val = o[2 * b];
  return V[b];
}

struct SearchOpt {
  double temp = 2.0;      // how much worse (points) a play may look and still be likely, when reading the others' plays
  double slip = 0.15;     // the chance of a play for no reason the network can see
  double beta = 1.0;      // how far to trust what their plays say (0: not at all, every deal as likely)
  double oppTemp = 0;     // the others' plays in the simulated games: the network's best (0) or one of the near best
  int ev = 1; double bonus = 0;   // your aim: points, with so many more for going out first; or (ev 0) going out first
  int stop = 0;           // > 0: a simulated game ends at your stop-th choice after this play, worth what the network says then
  double habit = 0;       // how likely, before anything is seen, one of the others is a player of habits
  double recall = 0.85;   // how likely it is still the player remembered (see Memory)
  double turn = 0.5;      // (after a hand: someone else sits there when more of the ideas than this are new ones)
  double near = 0.08;     // how far such a player's weights may be from those remembered
  double step = 0;        // ... and how often one of the numbers of the other kinds is one more or less
  double away = 0.05;     // of those: someone away, the game playing for them
  double hslip = 0.2;     // the chance that such a player does something else for once
  double hplay = 0;       // the same in the simulated games (it then plays as the network might, temperature 2)
  int chains = 8, burn = 60, thin = 8;
  int gap = 25;           // (after a hand: steps of a chain between two ideas taken from it)
  double fit = 0;         // how likely, before anything is seen, one of the others is best described by H_FIT
  int know = 1;           // tell the network what is known of the others (a network that was trained with it)
};
// What was learned of each seat in the hands before this one: a handful of ideas of what kind of player sits there, the
// more of them alike the surer. A new hand starts from these (and, in case someone else sits there now, from no idea).
// fit: what its plays say about its weights if it is of the kind H_FIT, over n hands: J how sure they make them (precision
// added), b = J x the weights they point to.
#define MAXMEM 64
struct FitSeen { double n, b[ND], J[ND][ND]; };
struct Memory { int n[4]; i8 who[4][MAXMEM]; Habit hab[4][MAXMEM]; FitSeen fit[4]; };
// What one hand adds: ideas after it, what it says about the weights, and how many of the ideas are new ones, not remembered
// (many: someone else has taken the seat)
struct Learned { Memory m; double fresh[4]; };
// Everyone met so far, at this table and before: how many, how many of them were like the network, of habits, of the kind
// H_FIT; and what their plays say about the weights people here have. New players are expected to be like them.
struct People { double n, kind[3]; FitSeen fit; };
struct FitPost { double t[ND], P[ND][ND], L[ND][ND]; };   // weights: the most likely ones, how sure (inverse covariance), its root
#define MAXH 120
struct Seen { Game g; Combo m; u64 later; };   // the position someone else played in, what they played, their cards played from then on
struct Search {
  Net N; SearchOpt o; Game g; int me;
  int nh; Seen h[MAXH];
  int nc; u64 ch[32][4]; double lw[32][4]; int at; bool ready;
  i8 who[32][4]; Habit hab[32][4];                // each chain's idea of each seat: 0 the network's equal, 1 a player of habits hab
  i8 rec[32][4];                                  // (1: an idea remembered, not a new one)
  const Memory* mem; const People* people;
  FitPost any, post[4]; double share[3]; bool known;   // what new players are expected to be like, the seats' own weights
  alignas(VB) float off[MAXW]; bool offOn;        // ... told to the network, for your own plays (netKnow)
  const i8* fixWho; const Habit* fixHab;          // (tests: what each seat really is, when the search is to be told)
  List L; int cc;                                 // (cc: the chain the deal being played out came from)
  Scratch w; Rng r{1};
  long evals;
};

// A = L L' (A positive; only its lower half is looked at)
static void cholesky(const double (*A)[ND], double (*L)[ND]) {
  for (int a = 0; a < ND; a++) for (int b = 0; b <= a; b++) { double s = A[a][b]; for (int c = 0; c < b; c++) s -= L[a][c] * L[b][c]; L[a][b] = a == b ? __builtin_sqrt(s > 1e-9 ? s : 1e-9) : s / L[b][b]; }
}
static void backL(const double (*L)[ND], const double* y, double* x) { for (int a = ND - 1; a >= 0; a--) { double s = y[a]; for (int c = a + 1; c < ND; c++) s -= L[c][a] * x[c]; x[a] = s / L[a][a]; } }   // L' x = y
static void solve(const double (*L)[ND], const double* g, double* x) { double y[ND]; for (int a = 0; a < ND; a++) { double s = g[a]; for (int c = 0; c < a; c++) s -= L[a][c] * y[c]; y[a] = s / L[a][a]; } backL(L, y, x); }   // L L' x = g
static void inverse(const double (*A)[ND], double (*B)[ND]) { double L[ND][ND], e[ND], x[ND]; cholesky(A, L); for (int a = 0; a < ND; a++) { for (int b = 0; b < ND; b++) e[b] = a == b; solve(L, e, x); for (int b = 0; b < ND; b++) B[b][a] = x[b]; } for (int a = 0; a < ND; a++) for (int b = 0; b < a; b++) B[a][b] = B[b][a] = (B[a][b] + B[b][a]) / 2; }
#define B2_ALL(a, b) for (int a = 0; a < ND; a++) for (int b = 0; b < ND; b++)
static void simPrior(double (*P)[ND]) { for (int a = 0, k = 0; a < ND; a++) for (int b = 0; b <= a; b++, k++) P[a][b] = P[b][a] = FIT_P[k]; }
// Players differ from each other by WITHIN of the spread of the simulated ones (FIT_P), and the average player of a place
// from theirs by the rest: that is learned from the people met.
#define WITHIN 0.4
// what a new player's weights are likely to be
static void fitAny(const People* pp, FitPost& f) {
  double P[ND][ND], C[ND][ND], M[ND][ND], h[ND]; simPrior(P);
  if (!pp || pp->fit.n <= 0) { for (int a = 0; a < ND; a++) f.t[a] = FIT_T[a]; B2_ALL(a, b) f.P[a][b] = P[a][b]; cholesky(f.P, f.L); return; }
  inverse(P, C); for (int a = 0; a < ND; a++) { h[a] = pp->fit.b[a]; for (int b = 0; b < ND; b++) { h[a] += P[a][b] / (1 - WITHIN) * FIT_T[b]; M[a][b] = P[a][b] / (1 - WITHIN) + pp->fit.J[a][b]; } }
  double L[ND][ND], V[ND][ND]; cholesky(M, L); solve(L, h, f.t); inverse(M, V); B2_ALL(a, b) V[a][b] += WITHIN * C[a][b]; inverse(V, f.P); cholesky(f.P, f.L);
}
// ... of a player whose plays have said e
static void fitOf(const FitPost& any, const FitSeen& e, FitPost& f) {
  double h[ND]; for (int a = 0; a < ND; a++) { h[a] = e.b[a]; for (int b = 0; b < ND; b++) { h[a] += any.P[a][b] * any.t[b]; f.P[a][b] = any.P[a][b] + e.J[a][b]; } }
  cholesky(f.P, f.L); solve(f.L, h, f.t);
}
// ... as the network is told: how far from the average simulated player, in directions in which players differ by 1 and
// independently; the less is known, the nearer to 0
static_assert(NKN == ND);
static void knowOf(const double* t, float* z) {
  static B2_TLS double L[ND][ND]; static B2_TLS bool have = false; if (!have) { double P[ND][ND]; simPrior(P); cholesky(P, L); have = true; }
  for (int k = 0; k < ND; k++) { double x = 0; for (int a = k; a < ND; a++) x += L[a][k] * (t[a] - FIT_T[a]); z[k] = (float)(x > 4 ? 4 : x < -4 ? -4 : x); }
}
// a player gone (seat q of M): one more of the people met
static void peopleAdd(People& pp, const Memory& M, int q) {
  if (!M.n[q]) return;
  double k[3] = {0, 0, 0}; for (int i = 0; i < M.n[q]; i++) k[!M.who[q][i] ? 0 : M.hab[q][i].kind == H_FIT ? 2 : 1] += 1.0 / M.n[q];
  pp.n += 1; for (int i = 0; i < 3; i++) pp.kind[i] += k[i];
  const FitSeen& e = M.fit[q]; if (e.n <= 0) return;
  double P[ND][ND], A[ND][ND], x[ND], K[ND][ND]; simPrior(P); B2_ALL(a, b) P[a][b] = P[a][b] / WITHIN + e.J[a][b]; inverse(P, A);
  for (int a = 0; a < ND; a++) { x[a] = 0; for (int b = 0; b < ND; b++) x[a] += A[a][b] * e.b[b]; } B2_ALL(a, b) { K[a][b] = 0; for (int c = 0; c < ND; c++) K[a][b] += A[a][c] * e.J[c][b]; }
  for (int a = 0; a < ND; a++) { double s = e.b[a]; for (int b = 0; b < ND; b++) s -= e.J[a][b] * x[b]; pp.fit.b[a] += s; for (int b = 0; b < ND; b++) { double y = e.J[a][b]; for (int c = 0; c < ND; c++) y -= e.J[a][c] * K[c][b]; pp.fit.J[a][b] += y; } }
  pp.fit.n += 1;
  if (pp.fit.n > 400) { const double z = 400 / pp.fit.n; pp.fit.n *= z; for (int a = 0; a < ND; a++) { pp.fit.b[a] *= z; for (int b = 0; b < ND; b++) pp.fit.J[a][b] *= z; } }   // (so that it keeps following them)
  if (pp.n > 400) { const double z = 400 / pp.n; pp.n *= z; for (int i = 0; i < 3; i++) pp.kind[i] *= z; }
}
// what the search takes the others for before it looks at the hand (S.mem, S.people)
static void searchKnow(Search& S) {
  fitAny(S.people, S.any);
  for (int q = 0; q < 4; q++) if (S.mem && S.mem->fit[q].n > 0) fitOf(S.any, S.mem->fit[q], S.post[q]); else S.post[q] = S.any;
  const double w[3] = {(1 - S.o.fit) * (1 - S.o.habit), (1 - S.o.fit) * S.o.habit, S.o.fit}; for (int i = 0; i < 3; i++) S.share[i] = S.people ? (10 * w[i] + S.people->kind[i]) / (10 + S.people->n) : w[i];
  float z[3 * NKN]; const bool any = S.o.know && (S.people || S.mem); if (any) for (int j = 0; j < 3; j++) knowOf(S.post[(S.me + 1 + j) & 3].t, z + j * NKN);
  S.offOn = any && netKnow(S.N, z, S.off); S.known = true;
}
static const float* about(Search& S) { if (!S.known) searchKnow(S); return S.offOn ? S.off : 0; }
// weights as likely as f makes them
static void drawFit(Rng& r, const FitPost& f, Habit& h) {
  double z[ND], x[ND]; for (int a = 0; a < ND; a++) z[a] = bell(r); backL(f.L, z, x);
  h.kind = H_FIT; for (int a = 0; a < NF; a++) h.w[a] = f.t[a] + x[a]; h.q = f.t[NF] + x[NF];
}
// what a player of the kind H_FIT thinks of each of the n plays C (out: the network's results for them)
static void fitScores(const Game& g, int p, const Habit& h, const Combo* C, int n, const float* out, double* u) {
  const u64 U = ALL52 & ~g.hand[p] & ~g.played; const int s0 = splitHand(g.hand[p]).steps;
  for (int i = 0; i < n; i++) u[i] = scoreS(g, p, C[i], s0, U, h.w) + h.q * out[2 * i] / 2;
}

// how well hand H (now) for seat q explains its plays so far
static double explain(Search& S, int q, u64 H, const Habit* hb) {
  double s = 0;
  for (int k = 0; k < S.nh; k++) {
    if (S.h[k].g.cur != q) continue;
    Game& t = S.h[k].g; const Combo& m = S.h[k].m;
    const u64 keep = t.hand[q]; t.hand[q] = H | S.h[k].later;
    int n = fastCands(t, q, S.w.C); double p; Combo ob;
    if (hb && hb->kind == H_AUTO) { S.L.n = n; for (int i = 0; i < n; i++) S.L.a[i] = S.w.C[i]; const Combo c = autoMove(t, S.L); p = c.type == m.type && countsKey(c.set) == countsKey(m.set) ? 1 : 0; n = n < 2 ? 2 : n; }
    else if (obviousC(t, q, S.w.C, n, ob)) p = !n || (ob.type == m.type && countsKey(ob.set) == countsKey(m.set)) ? 1 : 0, n = n ? n : 1;
    else {
      if (t.last.type != T_PASS) S.w.C[n++] = PASS();
      if (n == 1) p = 1;
      else if (hb && hb->kind == H_FIT) {
        netPlays(S.N, t, q, S.w.C, n, S.w.out); S.evals += n; static B2_TLS double u[MAXC]; fitScores(t, q, *hb, S.w.C, n, S.w.out, u);
        const u64 mk = countsKey(m.set); int at = -1; double b = -1e300, z = 0; for (int i = 0; i < n; i++) { if (u[i] > b) b = u[i]; if (S.w.C[i].type == m.type && countsKey(S.w.C[i].set) == mk) at = i; }
        for (int i = 0; i < n; i++) z += B2_EXP(u[i] - b); p = at < 0 ? 0 : B2_EXP(u[at] - b) / z;
      }
      else if (hb) { S.L.n = fastCands(t, q, S.L.a); const Combo c = habitChoice(t, q, S.L, *hb); p = c.type == m.type && countsKey(c.set) == countsKey(m.set) ? 1 : 0; }
      else {
        netPlays(S.N, t, q, S.w.C, n, S.w.out); S.evals += n;
        const u64 mk = countsKey(m.set); int at = -1; double b = -1e9, z = 0;
        for (int i = 0; i < n; i++) { if (S.w.out[2 * i] > b) b = S.w.out[2 * i]; if (S.w.C[i].type == m.type && countsKey(S.w.C[i].set) == mk) at = i; }
        for (int i = 0; i < n; i++) z += B2_EXP((S.w.out[2 * i] - b) / S.o.temp);
        p = at < 0 ? 0 : B2_EXP((S.w.out[2 * at] - b) / S.o.temp) / z;
      }
    }
    t.hand[q] = keep;
    const double sl = !hb ? S.o.slip : hb->kind == H_FIT ? 0.05 : S.o.hslip;
    s += B2_LOG((1 - sl) * p + sl / (n < 2 ? 2 : n));
  }
  return s * S.o.beta;
}
// (hands[me]: the cards left over, when more cards have not been seen than the others hold: some were played unread)
static void randomDeal(Search& S, u64* hands);
// an idea of what kind of player seat q is, before looking at this hand: remembered (old), or any
static int drawType(Search& S, int q, Habit& h, i8& old) {
  const Memory* M = S.mem; const int n = M ? M->n[q] : 0; if (!S.known) searchKnow(S);
  old = 0;
  if (n > 0 && S.r.uni() < S.o.recall) {
    const int i = S.r.below(n); old = 1; if (!M->who[q][i]) return 0;
    h = M->hab[q][i]; if (h.kind == H_FIT) { drawFit(S.r, S.post[q], h); return 1; }
    if (h.kind == H_S && S.r.below(2)) for (int k = 0; k < NF; k++) h.w[k] *= 1 + S.o.near * bell(S.r);   // (a little different, or they would soon all be the same)
    if (S.o.step > 0 && (h.kind == H_SMART || h.kind == H_SAVER || h.kind == H_BULLY) && S.r.uni() < S.o.step) { const int k = S.r.below(3); i8& v = !k ? h.sp.hold2 : k == 1 ? h.sp.holdTop : h.sp.dangerN; v = (i8)(v + (S.r.below(2) ? 1 : -1)); if (v < 1) v = 1; }
    return 1;
  }
  const double u = S.r.uni(); if (u < S.share[0]) return 0;
  if (u < S.share[0] + S.share[2]) { drawFit(S.r, S.any, h); return 1; }
  randomHabit(S.r, h, S.o.away); return 1;
}
static void randomDeal(Search& S, u64* hands) {
  u8 d[52]; int n = 0; for (u64 x = ALL52 & ~S.g.hand[S.me] & ~S.g.played; x; x &= x - 1) d[n++] = (u8)lowBit(x);
  for (int i = n - 1; i > 0; i--) { const int j = S.r.below(i + 1); const u8 t = d[i]; d[i] = d[j]; d[j] = t; }
  int k = 0; for (int q = 0; q < 4; q++) { hands[q] = 0; if (q != S.me) for (int i = cnt(S.g, q); i > 0 && k < n; i--) hands[q] |= 1ull << d[k++]; }
  while (k < n) hands[S.me] |= 1ull << d[k++];
}
// one step of a chain: 1 to 3 cards exchanged between two of the others (or one of them and the cards left over)
static void chainStep(Search& S, int c) {
  if (S.o.habit > 0 && !S.fixWho && S.r.below(5) == 0) {   // now and then another idea of what kind of player one of them is
    const int q = (S.me + 1 + S.r.below(3)) & 3; static B2_TLS Habit h; i8 old; const int w = drawType(S, q, h, old);
    if (!w && !S.who[c][q] && old == S.rec[c][q]) return;
    const double l = explain(S, q, S.ch[c][q], w ? &h : 0), lu = B2_LOG((S.r.next() + 1.0) / 4294967297.0);
    if (l - S.lw[c][q] >= lu) { S.who[c][q] = (i8)w; S.rec[c][q] = old; if (w) S.hab[c][q] = h; S.lw[c][q] = l; }
    return;
  }
  #define B2_HAB(q) (S.who[c][q] ? &S.hab[c][q] : 0)
  u64* H = S.ch[c]; const int pile = H[S.me] ? 1 : 0;
  int a = (S.me + 1 + S.r.below(3)) & 3, b = (S.me + 1 + S.r.below(3 + pile)) & 3;
  if (a == b || !H[a] || !H[b]) return;
  const int u = S.r.below(10); int k = u < 6 ? 1 : u < 9 ? 2 : 3;
  if (k > pc64(H[a])) k = pc64(H[a]); if (k > pc64(H[b])) k = pc64(H[b]);
  u64 xa = 0, xb = 0;
  for (int i = 0; i < k; i++) {
    u64 t = H[a] & ~xa; for (int j = S.r.below(pc64(t)); j > 0; j--) t &= t - 1; xa |= t & -t;
    t = H[b] & ~xb; for (int j = S.r.below(pc64(t)); j > 0; j--) t &= t - 1; xb |= t & -t;
  }
  const u64 na = (H[a] & ~xa) | xb, nb = (H[b] & ~xb) | xa;
  const double la = explain(S, a, na, B2_HAB(a)), old = S.lw[c][a] + S.lw[c][b];
  // (the chance to take it drawn first, so a hopeless first hand saves working out the second)
  const double lu = B2_LOG((S.r.next() + 1.0) / 4294967297.0);
  if (la - old < lu) return;   // (the second is at most 0)
  const double lb = b == S.me ? 0 : explain(S, b, nb, B2_HAB(b));
  if (la + lb - old < lu) return;
  H[a] = na; H[b] = nb; S.lw[c][a] = la; S.lw[c][b] = lb;
}
static void searchInit(Search& S, u32 seed) { S.r = Rng(seed); S.nc = S.o.chains > 32 ? 32 : S.o.chains; S.at = 0; S.ready = false; S.evals = 0; S.fixWho = 0; S.fixHab = 0; S.mem = 0; S.people = 0; S.known = false; }
static void searchBurn(Search& S) {
  int any = 0; for (int k = 0; k < S.nh; k++) any++;
  for (int c = 0; c < S.nc; c++) {
    randomDeal(S, S.ch[c]); S.lw[c][S.me] = 0;
    for (int q = 0; q < 4; q++) { S.rec[c][q] = 0; S.who[c][q] = q == S.me ? 0 : (i8)drawType(S, q, S.hab[c][q], S.rec[c][q]); if (S.fixWho) { S.who[c][q] = S.fixWho[q]; S.hab[c][q] = S.fixHab[q]; } }
    if (S.o.beta > 0 && any) { for (int q = 0; q < 4; q++) S.lw[c][q] = q == S.me ? 0 : explain(S, q, S.ch[c][q], B2_HAB(q)); for (int i = 0; i < S.o.burn; i++) chainStep(S, c); }
  }
  S.ready = true;
}
// the next deal of the others' cards
static void nextDeal(Search& S, Game& x) {
  x = S.g;
  if (S.o.habit <= 0 && (S.o.beta <= 0 || !S.nh)) { S.cc = -1; u64 h[4]; randomDeal(S, h); for (int q = 0; q < 4; q++) if (q != S.me) x.hand[q] = h[q]; return; }
  if (!S.ready) searchBurn(S);
  const int c = S.cc = S.at; S.at = (S.at + 1) % S.nc;
  if (S.o.beta <= 0 || !S.nh) { u64 h[4]; randomDeal(S, h); for (int q = 0; q < 4; q++) if (q != S.me) { S.ch[c][q] = h[q]; S.who[c][q] = (i8)drawType(S, q, S.hab[c][q], S.rec[c][q]); if (S.fixWho) { S.who[c][q] = S.fixWho[q]; S.hab[c][q] = S.fixHab[q]; } } }
  else
  for (int i = 0; i < S.o.thin; i++) chainStep(S, c);
  for (int q = 0; q < 4; q++) if (q != S.me) x.hand[q] = S.ch[c][q];
}
// seat q of the others plays, as the chain at hand (S.cc) takes it to
static void otherPlays(Search& S, Game& x, int q) {
  if (S.cc < 0 || !S.who[S.cc][q] || (S.o.hplay > 0 && S.r.uni() < S.o.hplay && S.hab[S.cc][q].kind != H_AUTO)) { applyMove(x, netMove(S.N, x, q, S.w, S.r, S.cc >= 0 && S.who[S.cc][q] ? 2 : S.o.oppTemp)); return; }
  const Habit& hb = S.hab[S.cc][q]; Combo c;
  if (hb.kind == H_FIT) {
    int n = fastCands(x, q, S.w.C);
    if (!obviousC(x, q, S.w.C, n, c)) {
      if (x.last.type != T_PASS) S.w.C[n++] = PASS();
      int at = 0; if (n > 1) {
        static B2_TLS double u[MAXC]; netPlays(S.N, x, q, S.w.C, n, S.w.out); fitScores(x, q, hb, S.w.C, n, S.w.out, u);
        double b = -1e300, z = 0; for (int i = 0; i < n; i++) if (u[i] > b) b = u[i]; for (int i = 0; i < n; i++) z += u[i] = B2_EXP(u[i] - b);
        double y = S.r.uni() * z; for (at = 0; at < n - 1; at++) { y -= u[at]; if (y <= 0) break; }
      }
      c = S.w.C[at];
    }
    applyMove(x, c); return;
  }
  S.L.n = fastCands(x, q, S.L.a);
  if (hb.kind == H_AUTO) c = autoMove(x, S.L);
  else if (!obviousC(x, q, S.L.a, S.L.n, c)) c = habitChoice(x, q, S.L, hb);
  applyMove(x, c);
}
// plays x on until your next real choice; the best play there by the network (false: the game ended first; the results in
// S.w.out, the play S.w.C[at])
static bool toChoice(Search& S, Game& x, int& at) {
  for (int k = 0; k < 400 && x.winner < 0; k++) {
    if (x.cur != S.me) { otherPlays(S, x, x.cur); continue; }
    int n = fastCands(x, S.me, S.w.C); Combo ob;
    if (obviousC(x, S.me, S.w.C, n, ob)) { applyMove(x, ob); continue; }
    if (x.last.type != T_PASS) S.w.C[n++] = PASS();
    if (n == 1) { applyMove(x, S.w.C[0]); continue; }
    netPlays(S.N, x, S.me, S.w.C, n, S.w.out, about(S));
    at = 0; double v = worth(S.w.out, S.o.ev, S.o.bonus); for (int i = 1; i < n; i++) { const double y = worth(S.w.out + 2 * i, S.o.ev, S.o.bonus); if (y > v) { v = y; at = i; } }
    return true;
  }
  return false;
}
// a game played on from x: your points at the end (or the network's value of your best play where it stops). z: what the
// network says at each of your next NZ choices on the way (your points where the game ends before)
#define NZ 3
static double playOutNet(Search& S, Game& x, float* z = 0) {
  int mine = 0;
  for (int at; mine < 100 && toChoice(S, x, at); applyMove(x, S.w.C[at])) { const float v = S.w.out[2 * at]; if (z && mine < NZ) z[mine] = v; if (++mine == S.o.stop) return v; }
  const double v = pointsFor(x, S.me); if (z) for (; mine < NZ; mine++) z[mine] = (float)v;
  return v;
}
// a swap game's hands after the swap: what the network says when it comes to your first choice, in points and (win) how likely
// you go out first. A sixth of the work of playing the game to its end, and far less of it luck.
static double handWorth(Search& S, Game& x, double* win) {
  int at; if (!toChoice(S, x, at)) { *win = x.winner == S.me; return pointsFor(x, S.me); }
  *win = 1 / (1 + B2_EXP(-(double)S.w.out[2 * at + 1])); return S.w.out[2 * at];
}

// Learning H_FIT's weights from a hand: each choice seat q had in it, with each of a few hands it may have held (`hands`,
// from the chains; its cards now, at the end), is a multinomial choice; the most likely weights given these and what was
// known before (f), by Newton's method; e: what the hand says about them.
#define FITHANDS 12
static void fitLearn(Search& S, int q, const u64* hands, int nh, const FitPost& f, FitSeen& e) {
  e.n = 0; for (int a = 0; a < ND; a++) { e.b[a] = 0; for (int b = 0; b < ND; b++) e.J[a][b] = 0; }
  struct Dec { int n, pick; float x[40][ND]; };
  static B2_TLS Dec D[MAXH / 2]; int nd = 0;   // (as many as fit; most seats have 4 to 8 choices a hand)
  int own = 0; for (int k = 0; k < S.nh; k++) if (S.h[k].g.cur == q) own++;
  if (!own) return; int each = (MAXH / 2) / own; if (each > nh) each = nh; if (each < 1) each = 1;
  for (int j = 0; j < each; j++) for (int k = 0; k < S.nh && nd < MAXH / 2; k++) {
    if (S.h[k].g.cur != q) continue;
    Game& t = S.h[k].g; const Combo& m = S.h[k].m; const u64 keep = t.hand[q]; t.hand[q] = hands[j] | S.h[k].later; Combo ob; int n = fastCands(t, q, S.w.C);
    if (!obviousC(t, q, S.w.C, n, ob)) {
      if (t.last.type != T_PASS) S.w.C[n++] = PASS();
      if (n > 1 && n <= 40) {
        netPlays(S.N, t, q, S.w.C, n, S.w.out); Dec& d = D[nd]; d.n = n; d.pick = -1; const u64 mk = countsKey(m.set), U = ALL52 & ~t.hand[q] & ~t.played; const int s0 = splitHand(t.hand[q]).steps;
        for (int i = 0; i < n; i++) { double x[NF]; featS(t, q, S.w.C[i], s0, U, x); for (int a = 0; a < NF; a++) d.x[i][a] = (float)x[a]; d.x[i][NF] = S.w.out[2 * i] / 2; if (S.w.C[i].type == m.type && countsKey(S.w.C[i].set) == mk) d.pick = i; }
        if (d.pick >= 0) nd++;
      }
    }
    t.hand[q] = keep;
  }
  if (!nd) return;
  const double wt = 1.0 / each; double t[ND], H[ND][ND], g[ND], L[ND][ND]; for (int a = 0; a < ND; a++) t[a] = f.t[a];
  auto chance = [&](const Dec& d, const double* x, double* p) { double b = -1e300, z = 0; for (int i = 0; i < d.n; i++) { p[i] = 0; for (int a = 0; a < ND; a++) p[i] += x[a] * d.x[i][a]; if (p[i] > b) b = p[i]; } for (int i = 0; i < d.n; i++) z += p[i] = B2_EXP(p[i] - b); for (int i = 0; i < d.n; i++) p[i] /= z; };
  auto good = [&](const double* x) { double s = 0, p[40]; for (int i = 0; i < nd; i++) { chance(D[i], x, p); s += wt * B2_LOG(p[D[i].pick] > 1e-12 ? p[D[i].pick] : 1e-12); } for (int a = 0; a < ND; a++) { double y = 0; for (int b = 0; b < ND; b++) y += f.P[a][b] * (x[b] - f.t[b]); s -= 0.5 * y * (x[a] - f.t[a]); } return s; };
  double cur = good(t);
  for (int it = 0; it < 20; it++) {
    for (int a = 0; a < ND; a++) { g[a] = 0; for (int b = 0; b < ND; b++) { H[a][b] = f.P[a][b]; g[a] -= f.P[a][b] * (t[b] - f.t[b]); } }
    for (int i = 0; i < nd; i++) {
      const Dec& d = D[i]; double p[40], m[ND]; chance(d, t, p); for (int a = 0; a < ND; a++) { m[a] = 0; for (int j = 0; j < d.n; j++) m[a] += p[j] * d.x[j][a]; g[a] += wt * (d.x[d.pick][a] - m[a]); }
      for (int j = 0; j < d.n; j++) for (int a = 0; a < ND; a++) { const double y = wt * p[j] * (d.x[j][a] - m[a]); for (int b = 0; b <= a; b++) H[a][b] += y * (d.x[j][b] - m[b]); }
    }
    for (int a = 0; a < ND; a++) for (int b = 0; b < a; b++) H[b][a] = H[a][b];
    if (it == 19) break;
    double x[ND], u[ND]; cholesky(H, L); solve(L, g, x);
    bool on = false; double st = 1; for (int k = 0; k < 10; k++, st /= 2) { for (int a = 0; a < ND; a++) u[a] = t[a] + st * x[a]; const double o = good(u); if (o > cur) { on = o - cur > 1e-3; cur = o; for (int a = 0; a < ND; a++) t[a] = u[a]; break; } }
    if (!on) it = 18;   // (once more, for how sure it is at the end)
  }
  e.n = 1; for (int a = 0; a < ND; a++) for (int b = 0; b < ND; b++) { e.J[a][b] = H[a][b] - f.P[a][b]; e.b[a] += H[a][b] * t[b] - f.P[a][b] * f.t[b]; }
}
static void fitAdd(FitSeen& x, const FitSeen& e) {   // (e.n 0: nothing)
  if (e.n <= 0) return;
  if (x.n <= 0) { x = e; return; }
  x.n += e.n; for (int a = 0; a < ND; a++) { x.b[a] += e.b[a]; for (int b = 0; b < ND; b++) x.J[a][b] += e.J[a][b]; }
}
// after a hand (its position and record in S as for the advice): what it says about each seat, over what S.mem and S.people
// hold; `most` ideas a seat
static void searchLearn(Search& S, Learned& T, int most) {
  static B2_TLS u64 hands[4][FITHANDS]; int nk = 0; for (int q = 0; q < 4; q++) { T.m.n[q] = 0; T.m.fit[q].n = 0; T.fresh[q] = 0; }
  if (most > MAXMEM) most = MAXMEM;
  if (!S.ready) searchBurn(S);
  const int every = most / FITHANDS > 1 ? most / FITHANDS : 1;
  for (int k = 0; T.m.n[(S.me + 1) & 3] < most; k++) {
    const int c = k % S.nc; for (int i = 0; i < S.o.gap; i++) chainStep(S, c);
    if (k % every == 0 && nk < FITHANDS) { for (int q = 0; q < 4; q++) hands[q][nk] = S.ch[c][q]; nk++; }
    for (int q = 0; q < 4; q++) if (q != S.me && T.m.n[q] < most) { T.m.who[q][T.m.n[q]] = S.who[c][q]; T.m.hab[q][T.m.n[q]++] = S.hab[c][q]; if (!S.rec[c][q]) T.fresh[q] += 1.0 / most; }
  }
  if (!S.known) searchKnow(S);
  if (S.o.fit > 0) for (int q = 0; q < 4; q++) if (q != S.me) fitLearn(S, q, hands[q], nk, T.fresh[q] > S.o.turn ? S.any : S.post[q], T.m.fit[q]);
}
// ... taken into the memory of the table, M; a seat with someone new in it starts over, and who was there before goes with
// the people met
static void memoryAdd(Memory& M, People* pp, const Learned& T, double turn) {
  for (int q = 0; q < 4; q++) {
    if (!T.m.n[q]) continue;
    const bool changed = M.n[q] > 0 && T.fresh[q] > turn; if (changed && pp) peopleAdd(*pp, M, q);
    if (!M.n[q] || changed) M.fit[q].n = 0;
    M.n[q] = T.m.n[q]; for (int i = 0; i < M.n[q]; i++) { M.who[q][i] = T.m.who[q][i]; M.hab[q][i] = T.m.hab[q][i]; }
    fitAdd(M.fit[q], T.m.fit[q]);
  }
}
static void memoryClear(Memory& M) { for (int q = 0; q < 4; q++) { M.n[q] = 0; M.fit[q].n = 0; } }

// ---- the position from what was seen of the hand so far (the page's record; plays may be missing or not read) ----
struct Ev { int seat; u64 set; int n; };   // in order: who, the cards (0: not read), how many (0: PASS)
static bool classify(u64 set, Combo& c) {
  static B2_TLS List L; L.n = 0; const int n = pc64(set);
  if (n == 1) genSingles(set, L); else if (n == 2) genPairs(set, L);
  else if (n == 5) { genStraights(set, L, true, true); genFulls(set, L); genQuads(set, L); } else if (n == 13) genDragon(set, L);
  for (int i = 0; i < L.n; i++) if (L.a[i].set == set) { c = L.a[i]; return true; }
  return false;
}
static inline u64 anyCards(int n) { return n <= 0 ? 0 : (1ull << n) - 1; }   // (a hand not known: only how many cards counts)
// mine: your cards now; count[q]: cards each seat has now; the table now: last, lastP, passed; played: every card known to
// be gone. Fills in S.g (the position now) and S.h (each choice the others had, what they made of it).
static void searchPrep(Search& S, u64 mine, const int* count, const Ev* ev, int ne, int swap, const Combo& last, int lastP, int passed, bool first, u64 played) {
  const int me = S.me; Game g; u64 h[4]; int c[4];
  static B2_TLS u8 ok[MAXH];   // whether anything can be concluded from S.h[i]
  h[me] = mine; for (int q = 0; q < 4; q++) c[q] = count[q];
  for (int i = 0; i < ne; i++) { c[ev[i].seat] += ev[i].n; if (ev[i].seat == me) h[me] |= ev[i].set; }
  for (int q = 0; q < 4; q++) if (q != me) h[q] = anyCards(c[q] > 13 ? 13 : c[q]);
  newGame(g, h, ne ? ev[0].seat : me, swap);
  int n = 0; bool table = true;   // table: the play on the table was read
  for (int i = 0; i < ne; i++) {
    const int q = ev[i].seat; Combo m = PASS(); bool read = true;
    if (ev[i].n) read = pc64(ev[i].set) == ev[i].n && classify(ev[i].set, m);
    // seats passed over must have passed (their sign not read); on an empty table, someone else leads than expected
    for (int k = 0; k < 4 && g.cur != q; k++) { if (g.last.type == T_PASS) { g.cur = (i8)q; break; } if (table) noteMove(g, g.cur, PASS()); else g.passed |= 1 << g.cur; nextTurn(g, g.cur); }
    if (!ev[i].n && g.last.type == T_PASS) continue;   // (a PASS sign still up from the round before)
    if (ev[i].n && read && table && g.last.type != T_PASS && !beats(m, g.last)) { g.last = PASS(); g.lastP = -1; g.passed = 0; }   // (a new round: passes not seen)
    if (q != me && n < MAXH) { S.h[n].g = g; S.h[n].m = m; S.h[n].later = ev[i].set; ok[n] = read && (table || g.last.type == T_PASS) ? 1 : ev[i].n && !read ? 2 : 0; n++; }
    if (!ev[i].n) { if (table) noteMove(g, q, m); else g.passed |= 1 << q; }
    else {
      c[q] -= ev[i].n;
      if (read) noteMove(g, q, m);
      else { g.played |= ev[i].set; g.by[q] |= ev[i].set; g.last = mk(ev[i].set, T_SINGLE, 0); g.lastP = (i8)q; g.first = false; }
      g.hand[q] = q == me ? g.hand[q] & ~ev[i].set : anyCards(c[q]); table = read;
    }
    nextTurn(g, q);
  }
  // their cards played from each choice on; from choices before cards that were not read, nothing is concluded
  u64 later[4] = {0, 0, 0, 0}; bool lost[4] = {false, false, false, false};
  for (int k = n - 1; k >= 0; k--) { const int q = S.h[k].g.cur; later[q] |= S.h[k].later; S.h[k].later = later[q]; if (ok[k] == 2) lost[q] = true; ok[k] = ok[k] == 1 && !lost[q]; }
  S.nh = 0; for (int k = 0; k < n; k++) if (ok[k]) S.h[S.nh++] = S.h[k];
  // the table now, as given
  g.hand[me] = mine; for (int q = 0; q < 4; q++) if (q != me) g.hand[q] = anyCards(count[q]);
  g.played = (played | g.played) & ~mine; g.last = last; g.lastP = (i8)lastP; g.passed = (u8)passed; g.cur = (i8)me; g.first = first; g.winner = -1;
  S.g = g;
}
