// 大老二 in C++: the rules, scoring, hand splitting and the two hand-written players, the same as engine.js (checked move
// by move by native/parity.sh). Used natively to train and measure the network, and in WebAssembly on the page.
// Cards: id = rank*4 + suit; rank 0..12 = 3 4 5 6 7 8 9 10 J Q K A 2; suit 0..3 = ♣ ♦ ♥ ♠. A set of cards is a 52-bit mask.
// No C++ library is used here (the WebAssembly build has none).
#pragma once
#include <stdint.h>
#include <stddef.h>
typedef uint64_t u64;
typedef uint32_t u32;
typedef uint16_t u16;
typedef uint8_t u8;
typedef int8_t i8;
typedef int16_t i16;

#ifndef B2_TLS
#define B2_TLS   // (native builds with several threads define it as thread_local)
#endif

enum { T_PASS = 0, T_SINGLE, T_PAIR, T_STRAIGHT, T_FULL, T_QUADS, T_SF, T_DRAGON };
struct Combo { u64 set; u8 type, key; };
static inline Combo mk(u64 set, int type, int key) { Combo c; c.set = set; c.type = (u8)type; c.key = (u8)key; return c; }
static inline Combo PASS() { return mk(0, T_PASS, 0); }

static const u64 ALL52 = (1ull << 52) - 1;
static inline int pc64(u64 x) { return __builtin_popcountll(x); }
static inline int nib(u64 H, int r) { return (int)(H >> (4 * r)) & 15; }
static inline int lowBit(u64 x) { return __builtin_ctzll(x); }
static inline int highBit(u64 x) { return 63 - __builtin_clzll(x); }
static const u8 PC4[16] = {0, 1, 1, 2, 1, 2, 2, 3, 1, 2, 2, 3, 2, 3, 3, 4};
static const u8 CTZ4[16] = {4, 0, 1, 0, 2, 0, 1, 0, 3, 0, 1, 0, 2, 0, 1, 0};
static const i8 MSB4[16] = {-1, 0, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 3, 3, 3, 3};
static const u8 WINR[10][5] = {{11, 12, 0, 1, 2}, {0, 1, 2, 3, 4}, {1, 2, 3, 4, 5}, {2, 3, 4, 5, 6}, {3, 4, 5, 6, 7}, {4, 5, 6, 7, 8}, {5, 6, 7, 8, 9}, {6, 7, 8, 9, 10}, {7, 8, 9, 10, 11}, {12, 0, 1, 2, 3}};
// (the five ranks of each straight as clubs)
static const u64 WINBITS[10] = {0x1100000000111ull, 0x11111ull, 0x111110ull, 0x1111100ull, 0x11111000ull, 0x111110000ull, 0x1111100000ull, 0x11111000000ull, 0x111110000000ull, 0x1000000001111ull};
static const u8 WINTOP[10] = {12, 4, 5, 6, 7, 8, 9, 10, 11, 12};

// ---- a list of plays ----
#define MAXL 6000
struct List {
  int n;
  Combo a[MAXL];
  void push(const Combo& c) { if (n < MAXL) a[n++] = c; }
};

static inline int sizeOf(const Combo& c) { return c.type == T_SINGLE ? 1 : c.type == T_PAIR ? 2 : c.type == T_DRAGON ? 13 : c.type == T_PASS ? 0 : 5; }
static inline bool isBomb(int t) { return t == T_QUADS || t == T_SF; }
static inline bool beats(const Combo& c, const Combo& last) {
  if (last.type == T_PASS) return true;
  if (c.type == T_DRAGON) return last.type != T_DRAGON || c.key > last.key;
  if (last.type == T_DRAGON) return false;
  if (c.type == T_SF) return last.type != T_SF || c.key > last.key;
  if (last.type == T_SF) return false;
  if (c.type == T_QUADS) return last.type != T_QUADS || c.key > last.key;
  if (last.type == T_QUADS) return false;
  return c.type == last.type && c.key > last.key;
}

// the ranks held (bit r set when the hand has a card of rank r)
static inline int ranksOf(u64 H) {
  u64 x = H | (H >> 1); x |= x >> 2; x &= 0x1111111111111ull;
  int m = 0;
  while (x) { m |= 1 << (lowBit(x) >> 2); x &= x - 1; }
  return m;
}
static inline int cnt4(u64 H, int r) { return PC4[nib(H, r)]; }

// ---- move generation (the same order as engine.js) ----
static inline void genSingles(u64 H, List& L, int above = -1) {
  u64 x = above >= 0 ? H & ~((2ull << above) - 1) : H;
  while (x) { int c = lowBit(x); x &= x - 1; L.push(mk(1ull << c, T_SINGLE, c)); }
}
static inline void genPairs(u64 H, List& L, int above = -1) {
  for (int r = above > 0 ? above >> 2 : 0; r < 13; r++) {
    int m = nib(H, r);
    if (PC4[m] < 2) continue;
    for (int i = 0; i < 4; i++) if (m >> i & 1) for (int j = i + 1; j < 4; j++) if (m >> j & 1) L.push(mk((u64)((1 << i) | (1 << j)) << (4 * r), T_PAIR, r * 4 + j));
  }
}
static inline bool winOk(u64 H, int o) { for (int i = 0; i < 5; i++) if (!nib(H, WINR[o][i])) return false; return true; }
static inline void genStraights(u64 H, List& L, bool wantPlain, bool wantSF) {
  for (int o = 0; o < 10; o++) {
    if (!winOk(H, o)) continue;
    const u8* R = WINR[o];
    int m[5]; for (int i = 0; i < 5; i++) m[i] = nib(H, R[i]);
    if (!wantPlain) {
      int both = m[0] & m[1] & m[2] & m[3] & m[4];
      if (wantSF) for (int a = 0; a < 4; a++) if (both >> a & 1) { u64 s = 0; for (int i = 0; i < 5; i++) s |= 1ull << (R[i] * 4 + a); L.push(mk(s, T_SF, o * 4 + a)); }
      continue;
    }
    int ti = 0; for (int i = 0; i < 5; i++) if (R[i] == WINTOP[o]) ti = i;
    int su[5];
    for (su[0] = 0; su[0] < 4; su[0]++) if (m[0] >> su[0] & 1)
      for (su[1] = 0; su[1] < 4; su[1]++) if (m[1] >> su[1] & 1)
        for (su[2] = 0; su[2] < 4; su[2]++) if (m[2] >> su[2] & 1)
          for (su[3] = 0; su[3] < 4; su[3]++) if (m[3] >> su[3] & 1)
            for (su[4] = 0; su[4] < 4; su[4]++) if (m[4] >> su[4] & 1) {
              u64 s = 0; for (int i = 0; i < 5; i++) s |= 1ull << (R[i] * 4 + su[i]);
              bool flush = su[1] == su[0] && su[2] == su[0] && su[3] == su[0] && su[4] == su[0];
              if (flush) { if (wantSF) L.push(mk(s, T_SF, o * 4 + su[0])); }
              else L.push(mk(s, T_STRAIGHT, o * 4 + su[ti]));
            }
  }
}
static inline void genFulls(u64 H, List& L) {
  for (int t = 0; t < 13; t++) {
    int mt = nib(H, t), nt = PC4[mt];
    if (nt < 3) continue;
    int trips[4], k = 0;
    if (nt == 3) trips[k++] = mt; else for (int b = 0; b < 4; b++) trips[k++] = mt & ~(1 << b);
    for (int p = 0; p < 13; p++) {
      if (p == t) continue;
      int mp = nib(H, p);
      if (PC4[mp] < 2) continue;
      for (int i = 0; i < 4; i++) if (mp >> i & 1) for (int j = i + 1; j < 4; j++) if (mp >> j & 1)
        for (int x = 0; x < k; x++) L.push(mk(((u64)trips[x] << (4 * t)) | ((u64)((1 << i) | (1 << j)) << (4 * p)), T_FULL, t));
    }
  }
}
static inline void genQuads(u64 H, List& L) {
  for (int q = 0; q < 13; q++) {
    if (nib(H, q) != 15) continue;
    for (int r = 0; r < 13; r++) { if (r == q) continue; int m = nib(H, r); for (int b = 0; b < 4; b++) if (m >> b & 1) L.push(mk((15ull << (4 * q)) | (1ull << (r * 4 + b)), T_QUADS, q)); }
  }
}
static inline bool isDragonHand(u64 H) { if (pc64(H) != 13) return false; for (int r = 0; r < 13; r++) if (!nib(H, r)) return false; return true; }
static inline void genDragon(u64 H, List& L) {
  if (!isDragonHand(H)) return;
  int s0 = CTZ4[nib(H, 0)]; bool same = true;
  for (int r = 0; r < 13; r++) if (nib(H, r) != 1 << s0) same = false;
  L.push(mk(H, T_DRAGON, same ? 1 : 0));
}

// ---- a game ----
struct Game {
  u64 hand[4], played;
  Combo last;            // the play on the table (T_PASS: none, whoever is to move leads)
  i8 lastP, cur, winner;
  u8 passed;             // who has passed in this round (bits)
  bool first;            // nothing played yet: the first play must hold ♣3
  Combo finalPlay;
  // what everyone can see of each seat so far (for the network): the cards it played, by kind of play, and the lowest
  // play of each kind it passed on (99: none)
  u64 by[4];
  u16 singles[4], pairs[4];   // ranks it played as a single / as a pair
  u8 fives[4];                // five-card plays made
  u8 pSingle[4], pPair[4], pStraight[4], pFull[4];
  u16 skipS[4], skipP[4];     // ranks it passed over when it beat a single (a pair) with a higher one than it needed
  u16 fiveR[4];               // ranks in its five-card plays
  u8 leadS[4], leadP[4];      // the rank of the last single (pair) it led with (99: none)
  u8 swap;                    // a swap game (every seat may have swapped cards before the first play)
};
static inline void newGame(Game& g, const u64* hands, int cur, int swap = 0) {
  for (int q = 0; q < 4; q++) { g.hand[q] = hands[q]; g.by[q] = 0; g.singles[q] = g.pairs[q] = 0; g.fives[q] = 0; g.pSingle[q] = g.pPair[q] = g.pStraight[q] = g.pFull[q] = 99; g.skipS[q] = g.skipP[q] = g.fiveR[q] = 0; g.leadS[q] = g.leadP[q] = 99; }
  g.played = 0; g.last = PASS(); g.lastP = -1; g.cur = (i8)cur; g.winner = -1; g.passed = 0; g.first = true; g.finalPlay = PASS(); g.swap = (u8)swap;
}
static inline int cnt(const Game& g, int q) { return pc64(g.hand[q]); }
static inline int nextActor(const Game& g, int p) { for (int k = 1; k <= 3; k++) { int q = (p + k) & 3; if (!(g.passed >> q & 1)) return q; } return p; }
static inline bool dingDa(const Game& g, int p) { int q = nextActor(g, p); return q != p && cnt(g, q) == 1; }
static inline void genLegal(const Game& g, int p, List& L) {
  const u64 H = g.hand[p]; const int lt = g.last.type;
  L.n = 0;
  if (lt == T_PASS) { genSingles(H, L); genPairs(H, L); genStraights(H, L, true, true); genFulls(H, L); genQuads(H, L); genDragon(H, L); }
  else {
    if (lt == T_SINGLE) genSingles(H, L, g.last.key);
    else if (lt == T_PAIR) genPairs(H, L, g.last.key);
    else if (lt == T_STRAIGHT) genStraights(H, L, true, false);
    else if (lt == T_FULL) genFulls(H, L);
    if (lt != T_DRAGON) { genQuads(H, L); genStraights(H, L, false, true); }
    genDragon(H, L);
    int k = 0; for (int i = 0; i < L.n; i++) if (beats(L.a[i], g.last)) L.a[k++] = L.a[i];
    L.n = k;
  }
  if (g.first) { int k = 0; for (int i = 0; i < L.n; i++) if (L.a[i].set & 1) L.a[k++] = L.a[i]; L.n = k; }
  if (dingDa(g, p)) { int top = highBit(H), k = 0; for (int i = 0; i < L.n; i++) if (L.a[i].type != T_SINGLE || L.a[i].key == top) L.a[k++] = L.a[i]; L.n = k; }
}
// what everyone sees of play c by seat p (the hands aside), and whose turn it is after it
static inline void noteMove(Game& g, int p, const Combo& c) {
  if (c.type == T_PASS) {
    g.passed |= 1 << p;
    const Combo& t = g.last;
    if (t.type == T_SINGLE) { if (t.key < g.pSingle[p]) g.pSingle[p] = t.key; }
    else if (t.type == T_PAIR) { if (t.key < g.pPair[p]) g.pPair[p] = t.key; }
    else if (t.type == T_STRAIGHT) { if (t.key < g.pStraight[p]) g.pStraight[p] = t.key; }
    else if (t.type == T_FULL) { if (t.key < g.pFull[p]) g.pFull[p] = t.key; }
  } else {
    g.played |= c.set; g.by[p] |= c.set;
    const int r = c.key >> 2, lr = g.last.key >> 2;
    if (c.type == T_SINGLE) { g.singles[p] |= 1 << r; if (g.last.type == T_PASS) g.leadS[p] = (u8)r; else if (g.last.type == T_SINGLE && r > lr) g.skipS[p] |= (1 << r) - (2 << lr); }
    else if (c.type == T_PAIR) { g.pairs[p] |= 1 << r; if (g.last.type == T_PASS) g.leadP[p] = (u8)r; else if (g.last.type == T_PAIR && r > lr) g.skipP[p] |= (1 << r) - (2 << lr); }
    else { g.fives[p]++; g.fiveR[p] |= (u16)ranksOf(c.set); }
    g.last = c; g.lastP = (i8)p; g.first = false;
  }
}
static inline void nextTurn(Game& g, int p) {
  for (int k = 1; k <= 4; k++) {
    int q = (p + k) & 3;
    if (q == g.lastP) { g.last = PASS(); g.passed = 0; g.cur = (i8)q; return; }
    if (!(g.passed >> q & 1)) { g.cur = (i8)q; return; }
  }
}
static inline void applyMove(Game& g, const Combo& c) {
  const int p = g.cur;
  noteMove(g, p, c);
  if (c.type != T_PASS) { g.hand[p] &= ~c.set; if (!g.hand[p]) { g.winner = (i8)p; g.finalPlay = c; return; } }
  nextTurn(g, p);
}

// ---- scoring (算分方式) ----
static inline int loserPoints(u64 h) {
  int n = pc64(h);
  if (!n) return 0;
  int m = 1;
  if (n >= 10) m *= 2;
  m <<= cnt4(h, 12);
  u64 rest = h;
  for (int r = 0; r < 13; r++) if (nib(h, r) == 15) { m *= 2; rest &= ~(15ull << (4 * r)); }
  if (pc64(rest) >= 5) for (int s = 0; s < 4; s++) {
    if (pc64(rest & (0x1111111111111ull << s)) < 5) continue;
    for (int o = 9; o >= 0; o--) { const u64 w = WINBITS[o] << s; if ((rest & w) == w) { m *= 2; rest &= ~w; } }
  }
  return n * m;
}
static inline int winnerMult(const Combo& c) {
  if (c.type == T_DRAGON || c.type == T_QUADS) return 2;
  if (c.type == T_SF) return (c.set >> 48) & 15 ? 4 : 2;
  if ((c.type == T_SINGLE || c.type == T_PAIR) && (c.key >> 2) == 12) return 2;
  if (c.type == T_STRAIGHT && (c.key >> 2) == 9) return 2;
  if (c.type == T_FULL && c.key == 12) return 2;
  return 1;
}
#define RAKE 0.85
static inline double pointsFor(const Game& g, int p) {
  if (g.winner < 0) return 0;
  int m = winnerMult(g.finalPlay);
  if (g.winner == p) { int s = 0; for (int q = 0; q < 4; q++) if (q != p) s += loserPoints(g.hand[q]); return RAKE * s * m; }
  return -(double)loserPoints(g.hand[p]) * m;
}

// ---- hand splitting: the fewest plays to empty a hand (at most two five-card ones), then the least weak ----
struct Split { u8 steps, nf; i16 weak; u8 f[2][3]; };
static inline u64 countsKey(u64 H) {   // how many cards of each rank, 4 bits a rank
  u64 x = H - ((H >> 1) & 0x5555555555555ull);
  return (x & 0x3333333333333ull) + ((x >> 2) & 0x3333333333333ull);
}
static inline int fiveWeak(const u8* f) { return f[0] == 0 ? 4 * (9 - f[1]) : f[0] == 1 ? 3 * (12 - f[1]) : 0; }
static inline int listFives(const i8* c, u8 out[][3], bool no2) {
  int n = 0;
  for (int o = 0; o < 10; o++) { const u8* R = WINR[o]; if (c[R[0]] && c[R[1]] && c[R[2]] && c[R[3]] && c[R[4]]) { out[n][0] = 0; out[n][1] = (u8)o; out[n][2] = 0; n++; } }
  for (int t = 0; t < 13; t++) if (c[t] >= 3) for (int p = 0; p < 13; p++) if (p != t && c[p] >= 2 && !(no2 && p == 12)) { out[n][0] = 1; out[n][1] = (u8)t; out[n][2] = (u8)p; n++; }
  for (int q = 0; q < 13; q++) if (c[q] == 4) {
    int k = -1;
    for (int r = 0; r < 13; r++) if (r != q && (c[r] & 1)) { k = r; break; }
    if (k < 0) for (int r = 0; r < 13; r++) if (r != q && c[r]) { k = r; break; }
    if (k >= 0) { out[n][0] = 2; out[n][1] = (u8)q; out[n][2] = (u8)k; n++; }
  }
  return n;
}
static inline void fiveApply(i8* c, const u8* f, int sg) {
  if (f[0] == 0) for (int i = 0; i < 5; i++) c[WINR[f[1]][i]] += sg;
  else if (f[0] == 1) { c[f[1]] += 3 * sg; c[f[2]] += 2 * sg; }
  else { c[f[1]] += 4 * sg; c[f[2]] += sg; }
}
static inline void psBoth(const i8* c, int& steps, int& weak) { steps = weak = 0; for (int r = 0; r < 13; r++) { int k = (c[r] >> 1) + (c[r] & 1); steps += k; weak += k * 3 * (12 - r); } }
static inline Split splitKey(u64 key, bool no2) {
  i8 c[13]; for (int r = 0; r < 13; r++) c[r] = (key >> (4 * r)) & 15;
  Split b; int s, w; psBoth(c, s, w); b.steps = (u8)s; b.weak = (i16)w; b.nf = 0;
  u8 A[64][3], B[64][3];
  const int nA = listFives(c, A, no2);
  for (int i = 0; i < nA; i++) {
    const u8* a = A[i];
    fiveApply(c, a, -1);
    psBoth(c, s, w); int s1 = 1 + s, w1 = fiveWeak(a) + w;
    if (s1 < b.steps || (s1 == b.steps && w1 < b.weak)) { b.steps = (u8)s1; b.weak = (i16)w1; b.nf = 1; b.f[0][0] = a[0]; b.f[0][1] = a[1]; b.f[0][2] = a[2]; }
    const int nB = listFives(c, B, no2);
    for (int j = 0; j < nB; j++) {
      const u8* d = B[j];
      fiveApply(c, d, -1);
      psBoth(c, s, w); int s2 = 2 + s, w2 = fiveWeak(a) + fiveWeak(d) + w;
      if (s2 < b.steps || (s2 == b.steps && w2 < b.weak)) { b.steps = (u8)s2; b.weak = (i16)w2; b.nf = 2; for (int k = 0; k < 3; k++) { b.f[0][k] = a[k]; b.f[1][k] = d[k]; } }
      fiveApply(c, d, +1);
    }
    fiveApply(c, a, +1);
  }
  return b;
}
// (the same hands come up again and again: a cache by the counts)
#define SPLIT_BITS 16
struct SplitEntry { u64 key; Split s; };
struct SplitCache { SplitEntry e[1 << SPLIT_BITS]; };
B2_TLS static SplitCache* g_split = 0;
static inline Split splitHand(u64 H) {
  const u64 key = countsKey(H) + 1;
  if (!g_split) return splitKey(key - 1, false);
  SplitEntry& e = g_split->e[(key * 0x9E3779B97F4A7C15ull) >> (64 - SPLIT_BITS)];
  if (e.key != key) { e.s = splitKey(key - 1, false); e.key = key; }
  return e.s;
}

// could one of the cards U beat play c? (bombs left out)
static inline bool beatableBy(const Combo& c, u64 U) {
  switch (c.type) {
    case T_SINGLE: return U && highBit(U) > c.key;
    case T_PAIR:
      for (int r = c.key >> 2; r < 13; r++) { int m = nib(U, r); if (PC4[m] < 2) continue; if (r > (c.key >> 2)) return true; if (r * 4 + MSB4[m] > c.key) return true; }
      return false;
    case T_STRAIGHT: {
      int o0 = c.key >> 2;
      for (int o = o0; o < 10; o++) { if (!winOk(U, o)) continue; if (o > o0) return true; if (MSB4[nib(U, WINTOP[o])] > (c.key & 3)) return true; }
      return false;
    }
    case T_FULL:
      for (int t = c.key + 1; t < 13; t++) if (cnt4(U, t) >= 3) for (int p = 0; p < 13; p++) if (p != t && cnt4(U, p) >= 2) return true;
      return false;
    case T_QUADS:
      for (int q = c.key + 1; q < 13; q++) if (nib(U, q) == 15) return true;
      return false;
    default: return false;
  }
}

// ---- the split as plays ----
static inline Combo pieceFive(u64 H, const u8* f) {
  if (f[0] == 0) {
    u64 s = 0; int su = -1; bool flush = true;
    for (int i = 0; i < 5; i++) { int r = WINR[f[1]][i], b = CTZ4[nib(H, r)]; s |= 1ull << (r * 4 + b); }
    for (int r = 0; r < 13; r++) { int m = nib(s, r); if (m) { int b = CTZ4[m]; if (su < 0) su = b; else if (b != su) flush = false; } }
    return flush ? mk(s, T_SF, f[1] * 4 + su) : mk(s, T_STRAIGHT, f[1] * 4 + CTZ4[nib(s, WINTOP[f[1]])]);
  }
  if (f[0] == 1) {
    int t = nib(H, f[1]), p = nib(H, f[2]);
    if (PC4[t] == 4) t &= ~(1 << MSB4[t]);
    while (PC4[p] > 2) p &= ~(1 << MSB4[p]);
    return mk(((u64)t << (4 * f[1])) | ((u64)p << (4 * f[2])), T_FULL, f[1]);
  }
  return mk((15ull << (4 * f[1])) | (1ull << (4 * f[2] + CTZ4[nib(H, f[2])])), T_QUADS, f[1]);
}
static inline int splitPieces(u64 H, const Split& sp, Combo* out) {
  int n = 0; u64 rest = H;
  for (int i = 0; i < sp.nf; i++) { Combo c = pieceFive(rest, sp.f[i]); out[n++] = c; rest &= ~c.set; }
  for (int r = 0; r < 13; r++) {
    int m = nib(rest, r);
    while (PC4[m] >= 2) { int a = CTZ4[m], b = CTZ4[m & ~(1 << a)], x = (1 << a) | (1 << b); out[n++] = mk((u64)x << (4 * r), T_PAIR, r * 4 + b); m &= ~x; }
    if (m) out[n++] = mk((u64)(1 << CTZ4[m]) << (4 * r), T_SINGLE, r * 4 + CTZ4[m]);
  }
  return n;
}
static inline double staticStrength(const Combo& c) {
  switch (c.type) {
    case T_SINGLE: return c.key / 51.0;
    case T_PAIR: return (c.key >> 2) / 12.0;
    case T_STRAIGHT: return (c.key >> 2) / 9.0;
    case T_FULL: return c.key / 12.0;
    default: return 1.0;
  }
}

// ---- the rule-based player (engine.js chooseSmart); its thresholds can be varied to make other players of the kind ----
struct SmartParams { i8 hold2, holdTop, dangerN; };
static const SmartParams SMART0 = {3, 4, 2};
static inline int minOpp(const Game& g, int p) { int m = 99; for (int q = 0; q < 4; q++) if (q != p) { int n = cnt(g, q); if (n < m) m = n; } return m; }
static inline Combo chooseSmart(const Game& g, int p, const List& L, const SmartParams& sp = SMART0) {
  const u64 H = g.hand[p];
  const bool lead = g.last.type == T_PASS;
  const int mo = minOpp(g, p);
  const Split s = splitHand(H);
  const u64 U = ALL52 & ~H & ~g.played;
  if (lead) {
    Combo P[14]; const int nP = splitPieces(H, s, P);
    const int top = dingDa(g, p) ? highBit(H) : -1;
    int bi = -1; double bv = 1e9;
    #define LEGAL_LEAD(c) ((!g.first || ((c).set & 1)) && (top < 0 || (c).type != T_SINGLE || (c).key == top))
    for (int i = 0; i < nP; i++) {
      if (!LEGAL_LEAD(P[i])) continue;
      double v = staticStrength(P[i]) - 0.01 * pc64(P[i].set);
      if (!beatableBy(P[i], U)) v += 2.0;
      if (mo <= sp.dangerN && P[i].type == T_SINGLE) v += 1.0;
      if (mo == 1 && P[i].type == T_SINGLE) v += 1.0;
      if (v < bv) { bv = v; bi = i; }
    }
    if (nP <= 2) for (int i = 0; i < nP; i++) if (!beatableBy(P[i], U) && LEGAL_LEAD(P[i])) return P[i];
    #undef LEGAL_LEAD
    if (bi >= 0) return P[bi];
    int best = -1, bs = 99, bw = 1 << 30;
    for (int j = 0; j < L.n; j++) { Split s2 = splitHand(H & ~L.a[j].set); if (s2.steps < bs || (s2.steps == bs && s2.weak < bw)) { bs = s2.steps; bw = s2.weak; best = j; } }
    return L.a[best];
  }
  int bi = -1;
  for (int i = 0; i < L.n; i++) {
    if (L.a[i].type != g.last.type) continue;
    if (bi >= 0 && L.a[i].key >= L.a[bi].key) continue;
    Split s2 = splitHand(H & ~L.a[i].set);
    if (s2.steps > s.steps - 1) continue;
    bi = i;
  }
  const bool danger = mo <= sp.dangerN || cnt(g, g.lastP) <= sp.dangerN || cnt(g, nextActor(g, p)) <= 1;
  if (bi >= 0) {
    const Combo& c = L.a[bi];
    const bool control = !beatableBy(c, U);
    if (((c.set >> 48) & 15) && s.steps > sp.hold2 && !danger) return PASS();
    if (control && s.steps > sp.holdTop && !danger && c.type == T_SINGLE && (c.key >> 2) >= 11) return PASS();
    return c;
  }
  if (danger) {
    int bj = -1;
    for (int i = 0; i < L.n; i++) if (L.a[i].type == g.last.type && (bj < 0 || L.a[i].key < L.a[bj].key)) bj = i;
    if (bj >= 0) return L.a[bj];
    for (int i = 0; i < L.n; i++) if (isBomb(L.a[i].type)) return L.a[i];
  }
  return PASS();
}

// ---- the weighted-feature player (engine.js chooseS) ----
#define NF 20
static const double W0[NF] = {-1.1228, -8.3961, -1.7984, -2.2582, -0.1346, 2.2337, 1.1253, -4.0744, -4.6846, -6.2163, -8.5345, -2.8312, -6.0181, -0.7081, -3.7308, 2.6877, 8.2185, -0.2297, 3.4056, 3.2099};
// how many plays of the split (splitPieces) someone holding any of the cards U could beat
static inline int nonCtrlOf(u64 H, const Split& sp, u64 U) {
  int n = 0; u64 rest = H;
  for (int i = 0; i < sp.nf; i++) { const Combo c = pieceFive(rest, sp.f[i]); rest &= ~c.set; if (beatableBy(c, U)) n++; }
  if (!U) return n;
  const int hU = highBit(U);
  int topPair = -1;   // the highest pair among U
  for (int r = hU >> 2; r >= 0; r--) { const int m = nib(U, r); if (PC4[m] >= 2) { topPair = r * 4 + MSB4[m]; break; } }
  while (rest) {
    const int r = lowBit(rest) >> 2; int m = nib(rest, r); rest &= ~(15ull << (4 * r));
    while (PC4[m] >= 2) { const int a = CTZ4[m], b = CTZ4[m & ~(1 << a)]; m &= ~((1 << a) | (1 << b)); if (topPair > r * 4 + b) n++; }
    if (m && hU > r * 4 + CTZ4[m]) n++;
  }
  return n;
}
static inline void featS(const Game& g, int p, const Combo& m, int steps0, u64 U, double* f) {
  for (int i = 0; i < NF; i++) f[i] = 0;
  const u64 H = g.hand[p];
  const bool pass = m.type == T_PASS, lead = g.last.type == T_PASS;
  const u64 H2 = H & ~m.set;
  const Split s2 = splitHand(H2);
  const int nonCtrl = nonCtrlOf(H2, s2, U), mo = minOpp(g, p);
  const int danger = mo <= 2 ? 1 : 0, mo1 = mo == 1 ? 1 : 0, nH = pc64(H);
  const double late = (nH < 8 ? 8 - nH : 0) / 8.0;
  f[0] = s2.steps; f[1] = s2.weak / 36.0; f[2] = nonCtrl; f[13] = nonCtrl * danger; f[14] = s2.steps * late;
  f[18] = (H2 && U) ? (highBit(H2) > highBit(U) ? 1 : 0) : 0;
  if (pass) { f[3] = 1; f[9] = danger; f[10] = mo1; }
  else {
    const int nm = pc64(m.set);
    f[4] = nm; f[5] = staticStrength(m);
    const bool ctrl = !beatableBy(m, U);
    f[6] = ctrl ? 1 : 0; f[7] = cnt4(m.set, 12); f[8] = isBomb(m.type) ? 1 : 0;
    f[15] = s2.steps - (steps0 - 1) > 0 ? s2.steps - (steps0 - 1) : 0;
    if (lead) {
      f[19] = ctrl ? 1 : 0;
      if (m.type == T_SINGLE) { f[11] = danger; f[12] = mo1; }
      if (nm == 5) f[16] = 1;
      if (m.type == T_PAIR) f[17] = 1;
    }
  }
}
static inline double scoreS(const Game& g, int p, const Combo& m, int steps0, u64 U, const double* w) {
  double f[NF]; featS(g, p, m, steps0, U, f);
  double v = 0; for (int k = 0; k < NF; k++) v += w[k] * f[k];
  return v;
}
// one play for each kind of hand it leaves (the one leaving the highest cards), in order of first appearance
static inline int candidates(u64 H, const List& L, Combo* C, int maxC) {
  int n = 0;
  static B2_TLS u64 sig[1024];
  for (int i = 0; i < L.n; i++) {
    const Combo& m = L.a[i];
    const u64 k = countsKey(m.set) * 8 + m.type;
    int at = -1; for (int j = n - 1; j >= 0; j--) if (sig[j] == k) { at = j; break; }
    if (at < 0) { if (n < maxC) { sig[n] = k; C[n++] = m; } continue; }
    const u64 a = H & ~m.set, b = H & ~C[at].set;
    if (a > b || (a == b && m.key < C[at].key)) C[at] = m;
  }
  return n;
}
#define MAXC 512
// the same plays as genLegal + candidates (in another order), made directly instead of from every choice of suits
static inline int fastCands(const Game& g, int p, Combo* C) {
  const u64 H = g.hand[p]; const int lt = g.last.type, lk = g.last.key; const bool lead = lt == T_PASS, first = g.first;
  int n = 0, m[13]; for (int r = 0; r < 13; r++) m[r] = nib(H, r);
  if (lt == T_DRAGON) { if (isDragonHand(H)) { static B2_TLS List L; L.n = 0; genDragon(H, L); for (int i = 0; i < L.n; i++) if (beats(L.a[i], g.last)) C[n++] = L.a[i]; } return n; }
  if (lead || lt == T_SINGLE) {
    if (dingDa(g, p)) { const int c = highBit(H); if ((lead || c > lk) && (!first || c == 0)) C[n++] = mk(1ull << c, T_SINGLE, c); }
    else if (first) C[n++] = mk(1, T_SINGLE, 0);
    else for (int r = lead ? 0 : lk >> 2; r < 13; r++) {
      int x = m[r]; if (!lead && r == lk >> 2) x &= ~((2 << (lk & 3)) - 1);
      if (x) { const int c = r * 4 + CTZ4[x]; C[n++] = mk(1ull << c, T_SINGLE, c); }
    }
  }
  if (lead || lt == T_PAIR) for (int r = lead ? 0 : lk >> 2; r < 13; r++) {
    if (PC4[m[r]] < 2) continue;
    if (first && r) break;
    if (first && !(m[0] & 1)) break;
    const int a = CTZ4[m[r]]; int y = m[r] & ~(1 << a);
    if (!lead && r == lk >> 2) { y &= ~((2 << (lk & 3)) - 1); if (!y) continue; }   // (its higher card must beat the pair's)
    const int b = CTZ4[y]; C[n++] = mk((u64)((1 << a) | (1 << b)) << (4 * r), T_PAIR, r * 4 + b);
  }
  // straights and straight flushes
  const bool plain = lead || lt == T_STRAIGHT;
  for (int o = 0; o < 10; o++) {
    const u8* R = WINR[o]; const int a0 = m[R[0]], a1 = m[R[1]], a2 = m[R[2]], a3 = m[R[3]], a4 = m[R[4]];
    if (!(a0 && a1 && a2 && a3 && a4)) continue;
    if (first && (o < 1 || o > 1) && o != 0 && o != 9) continue;   // (♣3 is only in A2345, 34567 and 23456)
    if (first && !(m[0] & 1)) continue;
    const int both = a0 & a1 & a2 & a3 & a4, top = WINTOP[o];
    if (plain && (lead || o >= lk >> 2)) {
      int mm[5] = {a0, a1, a2, a3, a4}; bool ok = true;
      for (int i = 0; i < 5; i++) {
        if (first && R[i] == 0) mm[i] = 1;
        if (!lead && o == lk >> 2 && R[i] == top) { mm[i] &= ~((2 << (lk & 3)) - 1); if (!mm[i]) ok = false; }
      }
      if (ok) {
        int su[5]; for (int i = 0; i < 5; i++) su[i] = CTZ4[mm[i]];
        if (su[0] == su[1] && su[0] == su[2] && su[0] == su[3] && su[0] == su[4]) {   // a flush: the least change that is not one
          ok = false;
          for (int r = 0; r < 13 && !ok; r++) for (int i = 0; i < 5; i++) if (R[i] == r) { const int y = mm[i] & ~(1 << su[i]); if (y) { su[i] = CTZ4[y]; ok = true; } break; }
        }
        if (ok) { u64 s = 0; int ts = 0; for (int i = 0; i < 5; i++) { s |= 1ull << (R[i] * 4 + su[i]); if (R[i] == top) ts = su[i]; } C[n++] = mk(s, T_STRAIGHT, o * 4 + ts); }
      }
    }
    if (both) for (int s = 0; s < 4; s++) if (both >> s & 1) {
      if (first && s) break;
      if (lt == T_SF && o * 4 + s <= lk) continue;
      u64 x = 0; for (int i = 0; i < 5; i++) x |= 1ull << (R[i] * 4 + s);
      C[n++] = mk(x, T_SF, o * 4 + s); break;
    }
  }
  if (lead || lt == T_FULL) for (int t = lead ? 0 : lk + 1; t < 13; t++) {
    if (PC4[m[t]] < 3) continue;
    const int tr = PC4[m[t]] == 4 ? 7 : m[t];
    for (int q = 0; q < 13; q++) {
      if (q == t || PC4[m[q]] < 2) continue;
      if (first && ((t && q) || !(m[0] & 1))) continue;
      const int a = CTZ4[m[q]], b = CTZ4[m[q] & ~(1 << a)];
      C[n++] = mk(((u64)tr << (4 * t)) | ((u64)((1 << a) | (1 << b)) << (4 * q)), T_FULL, t);
    }
  }
  if (lt != T_SF) for (int q = lt == T_QUADS ? lk + 1 : 0; q < 13; q++) {
    if (m[q] != 15) continue;
    for (int r = 0; r < 13; r++) { if (r == q || !m[r]) continue; if (first && ((q && r) || !(m[0] & 1))) continue; C[n++] = mk((15ull << (4 * q)) | (1ull << (r * 4 + CTZ4[m[r]])), T_QUADS, q); }
  }
  if (isDragonHand(H) && (!first || (H & 1))) { int s0 = CTZ4[m[0]]; bool sm = true; for (int r = 0; r < 13; r++) if (m[r] != 1 << s0) sm = false; C[n++] = mk(H, T_DRAGON, sm ? 1 : 0); }
  return n;
}
// the same play with other suits, where the hand has a choice (m itself among them; at most MAXV)
#define MAXV 48
static inline int suitChoices(const Game& g, int p, const Combo& m, Combo* out) {
  const u64 H = g.hand[p]; out[0] = m;
  if (m.type == T_PASS || m.type == T_DRAGON || (m.type == T_SINGLE && dingDa(g, p))) return 1;
  u8 opt[5][6]; int no[5], rk[5], k = 0; long total = 1;
  for (u64 x = m.set; x; ) {
    const int r = lowBit(x) >> 2, h = nib(H, r), c = PC4[nib(m.set, r)]; x &= ~(15ull << (4 * r)); rk[k] = r; no[k] = 0;
    for (int b = 1; b < 16; b++) if ((b & ~h) == 0 && PC4[b] == c) opt[k][no[k]++] = (u8)b;
    total *= no[k]; k++;
  }
  if (total <= 1) return 1;
  const int top = m.type == T_STRAIGHT || m.type == T_SF ? WINTOP[m.key >> 2] : -1;
  int n = 0, at[5] = {0, 0, 0, 0, 0};
  // (too many: the other ranks keep their suits, only the one that decides which is higher changes)
  const bool few = total > MAXV;
  while (true) {
    u64 s = 0; bool ok = true;
    for (int i = 0; i < k; i++) { s |= (u64)opt[i][at[i]] << (4 * rk[i]); if (few && rk[i] != top && opt[i][at[i]] != nib(m.set, rk[i])) ok = false; }
    if (ok) {
      Combo c = m; c.set = s;
      if (m.type == T_SINGLE) c.key = (u8)lowBit(s); else if (m.type == T_PAIR) c.key = (u8)highBit(s);
      else if (top >= 0) {
        const u64 a = 0x1111111111111ull; const bool flush = !(s & ~a) || !(s & ~(a << 1)) || !(s & ~(a << 2)) || !(s & ~(a << 3));
        if (flush != (m.type == T_SF)) ok = false; c.key = (u8)((m.key & ~3) | CTZ4[nib(s, top)]);
      }
      if (ok && beats(c, g.last) && (!g.first || (s & 1)) && n < MAXV) out[n++] = c;
    }
    int i = 0; while (i < k && ++at[i] == no[i]) at[i++] = 0;
    if (i == k) break;
  }
  if (!n) { out[0] = m; return 1; }
  return n;
}
// going out now, or a lead with no choice (as `obvious`, from fastCands' plays)
static inline bool obviousC(const Game& g, int p, const Combo* C, int n, Combo& out) {
  if (!n) { out = PASS(); return true; }
  const int nH = cnt(g, p);
  if (nH <= 5 || nH == 13) for (int i = 0; i < n; i++) if (sizeOf(C[i]) == nH) { out = C[i]; return true; }
  if (n == 1 && g.last.type == T_PASS) { out = C[0]; return true; }
  return false;
}
static inline Combo chooseS(const Game& g, int p, const List& L, const double* w) {
  Combo C[MAXC]; const u64 H = g.hand[p];
  int n = candidates(H, L, C, MAXC - 1);
  if (g.last.type != T_PASS) C[n++] = PASS();
  const u64 U = ALL52 & ~H & ~g.played; const int steps0 = splitHand(H).steps;
  double bv = -1e18; int bi = 0;
  for (int i = 0; i < n; i++) { double v = scoreS(g, p, C[i], steps0, U, w); if (v > bv + 1e-12) { bv = v; bi = i; } }
  return C[bi];
}

// ---- random numbers: mulberry32, as in engine.js ----
struct Rng {
  u32 a;
  explicit Rng(u32 s = 1) : a(s) {}
  u32 next() { a += 0x6D2B79F5u; u32 t = a; t = (t ^ (t >> 15)) * (t | 1); t ^= t + (t ^ (t >> 7)) * (t | 61); return t ^ (t >> 14); }
  u32 below(u32 n) { return (u32)(((u64)next() * n) >> 32); }
  double uni() { return next() / 4294967296.0; }
};
static inline void dealHands(u32 seed, u64* hands) {
  Rng r(seed); u8 d[52]; for (int i = 0; i < 52; i++) d[i] = (u8)i;
  for (int i = 51; i > 0; i--) { int j = r.below(i + 1); u8 t = d[i]; d[i] = d[j]; d[j] = t; }
  for (int q = 0; q < 4; q++) { hands[q] = 0; for (int i = 0; i < 13; i++) hands[q] |= 1ull << d[q * 13 + i]; }
}

static inline bool same(const Combo& a, const Combo& b) { return a.type == b.type && a.set == b.set; }
// going out now, or the only lead: nothing to think about. L as from genLegal.
static inline bool obvious(const Game& g, int p, const List& L, Combo& out) {
  if (!L.n) { out = PASS(); return true; }
  const int nH = cnt(g, p);
  if (nH <= 5 || nH == 13) for (int i = 0; i < L.n; i++) if (sizeOf(L.a[i]) == nH) { out = L.a[i]; return true; }
  if (L.n == 1 && g.last.type == T_PASS) { out = L.a[0]; return true; }
  return false;
}
static inline Combo playSmart(const Game& g, int p, List& L) { genLegal(g, p, L); Combo o; if (obvious(g, p, L, o)) return o; return chooseSmart(g, p, L); }
static inline Combo playS(const Game& g, int p, List& L, const double* w = W0) { genLegal(g, p, L); Combo o; if (obvious(g, p, L, o)) return o; return chooseS(g, p, L, w); }

// ---- 換牌局: what the others are taken to swap (swap.js autoSwap): their loose singles from 3 to 10, lowest first, up to 3
static inline u64 autoSwap(u64 H, int maxRank = 7, int k = 3) {
  Combo P[14]; const Split sp = splitHand(H); const int nP = splitPieces(H, sp, P);
  u64 s = 0; for (int i = 0; i < nP; i++) if (P[i].type == T_SINGLE && (P[i].key >> 2) <= maxRank) s |= P[i].set;
  while (pc64(s) > k) s &= ~(1ull << highBit(s));
  return s;
}
// everyone's given cards taken out, shuffled together, and as many as each gave dealt back
static inline void swapCards(u64* h, const u64* gave, Rng& r) {
  u8 pool[12]; int n = 0;
  for (int q = 0; q < 4; q++) for (u64 x = gave[q]; x; x &= x - 1) pool[n++] = (u8)lowBit(x);
  for (int i = n - 1; i > 0; i--) { const int j = r.below(i + 1); const u8 t = pool[i]; pool[i] = pool[j]; pool[j] = t; }
  int k = 0; for (int q = 0; q < 4; q++) { const int c = pc64(gave[q]); h[q] &= ~gave[q]; for (int i = 0; i < c; i++) h[q] |= 1ull << pool[k++]; }
}
// what someone may give: mostly loose low cards, more or fewer of them, now and then nothing
static inline u64 othersSwap(u64 H, Rng& r) {
  const double u = r.uni();
  return u < 0.15 ? 0 : u < 0.75 ? autoSwap(H) : autoSwap(H, 4 + r.below(6), 1 + r.below(3));
}
