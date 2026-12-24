// The network and its search as WebAssembly for the page (see nn.js for the JavaScript side). One instance per thread.
// Numbers go in and out through io(); cards as two 32-bit halves of the 52-bit set (♣3 is bit 0).
#define B2_TLS
#include "search.h"

extern "C" u8 __heap_base;
static u8* g_top = 0;
static u8* take(size_t n) {   // memory, never given back
  if (!g_top) g_top = (u8*)(((size_t)&__heap_base + 63) & ~(size_t)63);
  u8* p = g_top; g_top = (u8*)(((size_t)g_top + n + 63) & ~(size_t)63);
  const size_t have = __builtin_wasm_memory_size(0) << 16;
  if ((size_t)g_top > have) __builtin_wasm_memory_grow(0, ((size_t)g_top - have + 65535) >> 16);
  return p;
}
extern "C" {
void* memcpy(void* d, const void* s, size_t n) { __builtin_memcpy(d, s, n); return d; }   // (bulk memory: one instruction)
void* memset(void* d, int c, size_t n) { __builtin_memset(d, c, n); return d; }
void* memmove(void* d, const void* s, size_t n) { __builtin_memmove(d, s, n); return d; }
}
#define EXPORT(name) extern "C" __attribute__((export_name(#name)))

#define NIO 16384
static int g_io[NIO];
static Search* S = 0;
static Combo g_play[MAXC]; static int g_n = 0;
static float* g_val = 0;            // results: per play, deal by deal
#define MAXDEALS 4096
#define MAXPLAY 64

EXPORT(io) int* io() { return g_io; }
EXPORT(knows) int knows(int nin) { return nin == NIN || nin == NIN1; }   // (whether it can run a network with so many features)
// memory for a network of these widths (netSize numbers, as in the file); to be filled in before anything else
EXPORT(net) float* net(int nin, int w1, int w2, int w3) {
  if (!S) { S = (Search*)take(sizeof(Search)); g_split = (SplitCache*)take(sizeof(SplitCache)); g_val = (float*)take(sizeof(float) * MAXDEALS * MAXPLAY); S->o = SearchOpt(); S->r = Rng(1); S->me = 0; S->nh = 0; }
  float* m = (float*)take(netSize(nin, w1, w2, w3) * 4); netBind(S->N, m, nin, w1, w2, w3); return m;
}
EXPORT(netFloats) int netFloats(int nin, int w1, int w2, int w3) { return (int)netSize(nin, w1, w2, w3); }
EXPORT(vals) float* vals() { return g_val; }
EXPORT(maxDeals) int maxDeals() { return MAXDEALS; }
static inline u64 setAt(int i) { return (u64)(u32)g_io[i] | (u64)(u32)g_io[i + 1] << 32; }
static inline void putSet(int i, u64 s) { g_io[i] = (int)(u32)s; g_io[i + 1] = (int)(u32)(s >> 32); }

// what was learned of the others in the hands before (search.h Memory): io = for each of the seats 1 to 3 how many ideas,
// then each: 0 the network's equal or 1 a player of habits, its kind, three thresholds, 20 weights x 10000
#define MEMREC 25
static Memory g_mem; static bool g_memOn = false;
EXPORT(remember) void remember() {
  int a = 0; g_memOn = false;
  for (int q = 1; q < 4; q++) {
    int n = g_io[a++]; if (n < 0) n = 0; if (n > MAXMEM) n = MAXMEM; g_mem.n[q] = n; if (n) g_memOn = true;
    for (int i = 0; i < n; i++, a += MEMREC) { Habit& h = g_mem.hab[q][i]; g_mem.who[q][i] = (i8)g_io[a]; h.kind = (u8)g_io[a + 1]; h.sp.hold2 = (i8)g_io[a + 2]; h.sp.holdTop = (i8)g_io[a + 3]; h.sp.dangerN = (i8)g_io[a + 4]; for (int k = 0; k < NF; k++) h.w[k] = g_io[a + 5 + k] / 1e4; }
  }
}
// after a hand, its position and record set by position(): what it says about each seat, `most` ideas each, as remember takes
EXPORT(learn) void learn(int most) {
  static Memory m; for (int q = 0; q < 4; q++) m.n[q] = 0;
  searchLearn(*S, m, most); int a = 0;
  for (int q = 1; q < 4; q++) { g_io[a++] = m.n[q]; for (int i = 0; i < m.n[q]; i++, a += MEMREC) { const Habit& h = m.hab[q][i]; g_io[a] = m.who[q][i]; g_io[a + 1] = m.who[q][i] ? h.kind : 0; g_io[a + 2] = h.sp.hold2; g_io[a + 3] = h.sp.holdTop; g_io[a + 4] = h.sp.dangerN; for (int k = 0; k < NF; k++) g_io[a + 5 + k] = m.who[q][i] && h.kind == H_S ? (int)(h.w[k] * 1e4) : 0; } }
}
// what you are after: points (ev 1) with `bonus` more for going out first, or going out first alone (ev 0)
EXPORT(aim) void aim(int ev, double bonus) { S->o.ev = ev; S->o.bonus = bonus; }
// the position: io = [your cards (2), cards each seat has (4), swap game, table: type, key, cards (2), whose, who passed,
// opening play, cards known to be gone (2), how many events, then each: seat, cards (2), how many (0: PASS)]
EXPORT(position) int position(int seed, double temp, double slip, double beta, double habit, double hslip, int chains, int burn, int thin, int stop) {
  S->o.temp = temp; S->o.slip = slip; S->o.beta = beta; S->o.habit = habit; S->o.hslip = hslip; S->o.chains = chains; S->o.burn = burn; S->o.thin = thin; S->o.stop = stop; S->o.oppTemp = 0;
  static Ev ev[MAXH]; int ne = g_io[16]; if (ne > MAXH) ne = MAXH;
  for (int i = 0; i < ne; i++) { const int a = 17 + 4 * i; ev[i].seat = g_io[a]; ev[i].set = setAt(a + 1); ev[i].n = g_io[a + 3]; }
  Combo t = mk(setAt(9), g_io[7], g_io[8]);
  searchPrep(*S, setAt(0), g_io + 2, ev, ne, g_io[6], t, g_io[11], g_io[12], g_io[13] != 0, setAt(14));
  searchInit(*S, (u32)seed); if (g_memOn) S->mem = &g_mem;
  return S->nh;
}
// what it made of the record (for tests): io = [choices of the others it can conclude from, then for each seat: cards it
// played (2), ranks played as singles, as pairs, five-card plays, the lowest single, pair, straight, full house passed on]
EXPORT(seen) void seen() {
  const Game& g = S->g; g_io[0] = S->nh; int a = 1;
  for (int q = 0; q < 4; q++) { putSet(a, g.by[q]); g_io[a + 2] = g.singles[q]; g_io[a + 3] = g.pairs[q]; g_io[a + 4] = g.fives[q]; g_io[a + 5] = g.pSingle[q]; g_io[a + 6] = g.pPair[q]; g_io[a + 7] = g.pStraight[q]; g_io[a + 8] = g.pFull[q]; a += 9; }
}
// the plays to compare: io = n, then each: type, key, cards (2). Out: io = each one's value to the network (points x 1000,
// chance of going out first x 1e6)
EXPORT(plays) int plays() {
  g_n = g_io[0]; if (g_n > MAXC - 1) g_n = MAXC - 1;
  for (int i = 0; i < g_n; i++) { const int a = 1 + 4 * i; g_play[i] = mk(setAt(a + 2), g_io[a], g_io[a + 1]); }
  static float out[2 * MAXC]; netPlays(S->N, S->g, S->me, g_play, g_n, out);
  for (int i = 0; i < g_n; i++) { g_io[2 * i] = (int)(out[2 * i] * 1000); g_io[2 * i + 1] = (int)(1e6 / (1 + B2_EXP(-(double)out[2 * i + 1]))); }
  return g_n;
}
// a swap game before the first play: io = [your 13 cards (2), how many ways of swapping, each: the cards given (2)]. swaps
// then plays `count` tables for each way still in (as run does for plays): the others' hands at random, each giving some
// loose low cards or none, all of it shuffled and dealt back, and the hand played out by the network at every seat
static u64 g_mine = 0, g_gave[MAXPLAY];
EXPORT(swapSet) int swapSet(int seed, double habit) {
  g_mine = setAt(0); g_n = g_io[2] < MAXPLAY ? g_io[2] : MAXPLAY; for (int i = 0; i < g_n; i++) g_gave[i] = setAt(3 + 2 * i);
  S->o.habit = habit; S->o.stop = 0; S->o.oppTemp = 0; S->o.chains = 1; searchInit(*S, (u32)seed); S->nh = 0; if (g_memOn) S->mem = &g_mem; return g_n;
}
EXPORT(swaps) int swaps(int count, int aliveLo, int aliveHi) {
  if (count > MAXDEALS) count = MAXDEALS;
  const u64 alive = (u64)(u32)aliveLo | (u64)(u32)aliveHi << 32; Rng& r = S->r;
  for (int i = 0; i < g_n; i++) g_io[i] = 0;
  for (int d = 0; d < count; d++) {
    u8 k[39]; int n = 0; for (u64 x = ALL52 & ~g_mine; x; x &= x - 1) k[n++] = (u8)lowBit(x);
    for (int i = 38; i > 0; i--) { const int j = r.below(i + 1); const u8 t = k[i]; k[i] = k[j]; k[j] = t; }
    u64 h[4] = {g_mine, 0, 0, 0}, gave[4]; for (int i = 0; i < 39; i++) h[1 + i / 13] |= 1ull << k[i];
    for (int q = 1; q < 4; q++) gave[q] = othersSwap(h[q], r);
    const u32 mix = r.next(); S->cc = 0;
    for (int q = 1; q < 4; q++) S->who[0][q] = (i8)drawType(*S, q, S->hab[0][q]);
    for (int i = 0; i < g_n; i++) if (alive >> i & 1) {
      u64 x[4] = {h[0], h[1], h[2], h[3]}; gave[0] = g_gave[i]; Rng m(mix); swapCards(x, gave, m);
      int cur = 0; for (int q = 0; q < 4; q++) if (x[q] & 1) cur = q;
      Game g; newGame(g, x, cur, 1); g_val[i * MAXDEALS + d] = (float)playOutNet(*S, g); if (g.winner == S->me) g_io[i]++;
    }
  }
  return count;
}
// `count` deals for the plays whose bit is set in alive (the first MAXPLAY plays; two halves): vals[play * MAXDEALS + deal]
// = points; io[play] = times you went out first
EXPORT(run) int run(int count, int aliveLo, int aliveHi) {
  if (count > MAXDEALS) count = MAXDEALS;
  const u64 alive = (u64)(u32)aliveLo | (u64)(u32)aliveHi << 32; const int n = g_n < MAXPLAY ? g_n : MAXPLAY;
  for (int i = 0; i < n; i++) g_io[i] = 0;
  for (int d = 0; d < count; d++) {
    Game base; nextDeal(*S, base);
    for (int i = 0; i < n; i++) if (alive >> i & 1) { Game x = base; applyMove(x, g_play[i]); g_val[i * MAXDEALS + d] = (float)playOutNet(*S, x); if (x.winner == S->me) g_io[i]++; }
  }
  return count;
}
