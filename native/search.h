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
static Combo netMove(const Net& N, const Game& g, int p, Scratch& w, Rng& r, double temp, int ev = 1, double bonus = 0) {
  int n = fastCands(g, p, w.C); Combo o;
  if (obviousC(g, p, w.C, n, o)) return o;
  if (g.last.type != T_PASS) w.C[n++] = PASS();
  if (n == 1) return w.C[0];
  netPlays(N, g, p, w.C, n, w.out);
  int b = 0;
  if (!ev || bonus) { double v = worth(w.out, ev, bonus); for (int i = 1; i < n; i++) { const double x = worth(w.out + 2 * i, ev, bonus); if (x > v) { v = x; b = i; } } return w.C[b]; }
  for (int i = 1; i < n; i++) if (w.out[2 * i] > w.out[2 * b]) b = i;
  if (temp <= 0) return w.C[b];
  double t = 0; double e[MAXC]; for (int i = 0; i < n; i++) t += e[i] = B2_EXP((w.out[2 * i] - w.out[2 * b]) / temp);
  double x = r.uni() * t; for (int i = 0; i < n; i++) { x -= e[i]; if (x <= 0) return w.C[i]; }
  return w.C[b];
}

// m with the suits the network likes best
static Combo bestSuits(const Net& N, const Game& g, int p, const Combo& m, float* val = 0) {
  Combo V[MAXV]; float o[2 * MAXV]; const int n = suitChoices(g, p, m, V);
  if (n < 2) return m;
  netPlays(N, g, p, V, n, o); int b = 0; for (int i = 1; i < n; i++) if (o[2 * i] > o[2 * b]) b = i;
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
  double recall = 0.7;    // how likely it is still the player remembered (see Memory)
  double away = 0.05;     // of those: someone away, the game playing for them
  double hslip = 0.2;     // the chance that such a player does something else for once
  double hplay = 0;       // the same in the simulated games (it then plays as the network might, temperature 2)
  int chains = 8, burn = 60, thin = 8;
};
// What was learned of each seat in the hands before this one: a handful of ideas of what kind of player sits there, the
// more of them alike the surer. A new hand starts from these (and, in case someone else sits there now, from no idea).
#define MAXMEM 64
struct Memory { int n[4]; i8 who[4][MAXMEM]; Habit hab[4][MAXMEM]; };
#define MAXH 120
struct Seen { Game g; Combo m; u64 later; };   // the position someone else played in, what they played, their cards played from then on
struct Search {
  Net N; SearchOpt o; Game g; int me;
  int nh; Seen h[MAXH];
  int nc; u64 ch[32][4]; double lw[32][4]; int at; bool ready;
  i8 who[32][4]; Habit hab[32][4];                // each chain's idea of each seat: 0 the network's equal, 1 a player of habits hab
  const Memory* mem;
  const i8* fixWho; const Habit* fixHab;          // (tests: what each seat really is, when the search is to be told)
  List L; int cc;                                 // (cc: the chain the deal being played out came from)
  Scratch w; Rng r{1};
  long evals;
};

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
    const double sl = hb ? S.o.hslip : S.o.slip;
    s += B2_LOG((1 - sl) * p + sl / (n < 2 ? 2 : n));
  }
  return s * S.o.beta;
}
// (hands[me]: the cards left over, when more cards have not been seen than the others hold: some were played unread)
static void randomDeal(Search& S, u64* hands);
// an idea of what kind of player seat q is, before looking at this hand: remembered, or any
static int drawType(Search& S, int q, Habit& h) {
  const Memory* M = S.mem; const int n = M ? M->n[q] : 0;
  if (n > 0 && S.r.uni() < S.o.recall) {
    const int i = S.r.below(n); if (!M->who[q][i]) return 0;
    h = M->hab[q][i];
    if (h.kind == H_S && S.r.below(2)) for (int k = 0; k < NF; k++) h.w[k] *= 1 + 0.08 * bell(S.r);   // (a little different, or they would soon all be the same)
    return 1;
  }
  if (S.r.uni() >= S.o.habit) return 0;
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
    const int q = (S.me + 1 + S.r.below(3)) & 3; static B2_TLS Habit h; const int w = drawType(S, q, h);
    if (!w && !S.who[c][q]) return;
    const double l = explain(S, q, S.ch[c][q], w ? &h : 0), lu = B2_LOG((S.r.next() + 1.0) / 4294967297.0);
    if (l - S.lw[c][q] >= lu) { S.who[c][q] = (i8)w; if (w) S.hab[c][q] = h; S.lw[c][q] = l; }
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
static void searchInit(Search& S, u32 seed) { S.r = Rng(seed); S.nc = S.o.chains > 32 ? 32 : S.o.chains; S.at = 0; S.ready = false; S.evals = 0; S.fixWho = 0; S.fixHab = 0; S.mem = 0; }
static void searchBurn(Search& S) {
  int any = 0; for (int k = 0; k < S.nh; k++) any++;
  for (int c = 0; c < S.nc; c++) {
    randomDeal(S, S.ch[c]); S.lw[c][S.me] = 0;
    for (int q = 0; q < 4; q++) { S.who[c][q] = q == S.me ? 0 : (i8)drawType(S, q, S.hab[c][q]); if (S.fixWho) { S.who[c][q] = S.fixWho[q]; S.hab[c][q] = S.fixHab[q]; } }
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
  if (S.o.beta <= 0 || !S.nh) { u64 h[4]; randomDeal(S, h); for (int q = 0; q < 4; q++) if (q != S.me) { S.ch[c][q] = h[q]; S.who[c][q] = (i8)drawType(S, q, S.hab[c][q]); if (S.fixWho) { S.who[c][q] = S.fixWho[q]; S.hab[c][q] = S.fixHab[q]; } } }
  else
  for (int i = 0; i < S.o.thin; i++) chainStep(S, c);
  for (int q = 0; q < 4; q++) if (q != S.me) x.hand[q] = S.ch[c][q];
}
// a game played on from x: your points at the end (or the network's value of your best play where it stops)
static double playOutNet(Search& S, Game& x) {
  int mine = 0;
  for (int k = 0; k < 400 && x.winner < 0; k++) {
    if (S.o.stop > 0 && x.cur == S.me) {
      int n = fastCands(x, S.me, S.w.C); Combo ob;
      if (obviousC(x, S.me, S.w.C, n, ob)) { applyMove(x, ob); continue; }
      if (x.last.type != T_PASS) S.w.C[n++] = PASS();
      if (n == 1) { applyMove(x, S.w.C[0]); continue; }
      netPlays(S.N, x, S.me, S.w.C, n, S.w.out);
      int b = 0; for (int i = 1; i < n; i++) if (S.w.out[2 * i] > S.w.out[2 * b]) b = i;
      if (++mine >= S.o.stop) return S.w.out[2 * b];
      applyMove(x, S.w.C[b]); continue;
    }
    const int q = x.cur;
    if (q != S.me && S.cc >= 0 && S.who[S.cc][q] && !(S.o.hplay > 0 && S.r.uni() < S.o.hplay && S.hab[S.cc][q].kind != H_AUTO)) {
      S.L.n = fastCands(x, q, S.L.a); Combo c;
      if (S.hab[S.cc][q].kind == H_AUTO) c = autoMove(x, S.L);
      else if (!obviousC(x, q, S.L.a, S.L.n, c)) c = habitChoice(x, q, S.L, S.hab[S.cc][q]);
      applyMove(x, c);
    }
    else if (q == S.me) applyMove(x, netMove(S.N, x, q, S.w, S.r, 0, S.o.ev, S.o.bonus));
    else applyMove(x, netMove(S.N, x, q, S.w, S.r, S.cc >= 0 && S.who[S.cc][q] ? 2 : S.o.oppTemp));
  }
  return pointsFor(x, S.me);
}

// after a hand (its position and record in S as for the advice): what it says about each seat, for the hands to come;
// at most `most` ideas a seat, over what M held
static void searchLearn(Search& S, Memory& M, int most) {
  static B2_TLS Memory T; for (int q = 0; q < 4; q++) T.n[q] = 0;
  if (most > MAXMEM) most = MAXMEM;
  if (!S.ready) searchBurn(S);
  for (int k = 0; T.n[(S.me + 1) & 3] < most; k++) {
    const int c = k % S.nc; for (int i = 0; i < 25; i++) chainStep(S, c);
    for (int q = 0; q < 4; q++) if (q != S.me && T.n[q] < most) { T.who[q][T.n[q]] = S.who[c][q]; T.hab[q][T.n[q]++] = S.hab[c][q]; }
  }
  M = T;
}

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
