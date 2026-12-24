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
EXPORT(knows) int knows(int nin) { return nin == NINK || nin == NIN || nin == NIN1; }   // (whether it can run a network with so many features)
// memory for a network of these widths (netHalves numbers, as in the file); to be filled in, then ready(), before anything else
static u16* g_net = 0; static int g_size[4];
EXPORT(net) u16* net(int nin, int w1, int w2, int w3) {
  if (!S) { S = (Search*)take(sizeof(Search)); g_split = (SplitCache*)take(sizeof(SplitCache)); g_val = (float*)take(sizeof(float) * MAXDEALS * MAXPLAY); S->o = SearchOpt(); S->r = Rng(1); S->me = 0; S->nh = 0; }
  g_size[0] = nin; g_size[1] = w1; g_size[2] = w2; g_size[3] = w3; return g_net = (u16*)take(netSize(nin, w1, w2, w3) * 2);
}
EXPORT(netHalves) int netHalves(int nin, int w1, int w2, int w3) { return (int)netSize(nin, w1, w2, w3); }
EXPORT(ready) void ready() { netShort(S->N, g_net, (float*)take(restSize(g_size[2], g_size[3]) * 4), g_size[0], g_size[1], g_size[2], g_size[3]); }
EXPORT(vals) float* vals() { return g_val; }
EXPORT(maxDeals) int maxDeals() { return MAXDEALS; }
static inline u64 setAt(int i) { return (u64)(u32)g_io[i] | (u64)(u32)g_io[i + 1] << 32; }
static inline void putSet(int i, u64 s) { g_io[i] = (int)(u32)s; g_io[i + 1] = (int)(u32)(s >> 32); }

// what is known of the others (search.h Memory, People), through mem(): for each of the seats 1 to 3 how many ideas, then
// MAXMEM of them of MEMREC numbers each (0 the network's equal or 1 a player of habits, its kind, three thresholds, the
// weights, q), then FITREC numbers of what its plays say about its weights (hands, b, the lower half of J); then of the
// people met: how many, how many of each of three sorts, FITREC numbers; then, of a hand learned from, how new each seat's
// player looks
#define MEMREC (6 + NF)
#define FITREC (1 + ND + ND * (ND + 1) / 2)
#define SEATREC (1 + MAXMEM * MEMREC + FITREC)
#define PEOPLE (3 * SEATREC)
#define FRESH (PEOPLE + 4 + FITREC)
static Memory g_mem; static People g_people; static Learned g_got; static bool g_memOn = false, g_peopleOn = false;
static double g_memio[FRESH + 3];
EXPORT(mem) double* mem() { return g_memio; }
EXPORT(memSize) int memSize(int what) { return what == 0 ? MAXMEM : what == 1 ? MEMREC : FITREC; }
static void fitIn(FitSeen& f, const double* x) { f.n = x[0]; if (f.n > 0) for (int a = 0, k = 1 + ND; a < ND; a++) { f.b[a] = x[1 + a]; for (int b = 0; b <= a; b++, k++) f.J[a][b] = f.J[b][a] = x[k]; } }
static void fitOut(const FitSeen& f, double* x) { x[0] = f.n; if (f.n > 0) for (int a = 0, k = 1 + ND; a < ND; a++) { x[1 + a] = f.b[a]; for (int b = 0; b <= a; b++, k++) x[k] = f.J[a][b]; } }
static void seatsIn(Memory& m) {
  for (int q = 1; q < 4; q++) {
    const double* x = g_memio + (q - 1) * SEATREC; int n = (int)x[0]; if (n < 0) n = 0; if (n > MAXMEM) n = MAXMEM; m.n[q] = n; x++;
    for (int i = 0; i < n; i++) { const double* y = x + i * MEMREC; Habit& h = m.hab[q][i]; m.who[q][i] = (i8)y[0]; h.kind = (u8)y[1]; h.sp.hold2 = (i8)y[2]; h.sp.holdTop = (i8)y[3]; h.sp.dangerN = (i8)y[4]; for (int k = 0; k < NF; k++) h.w[k] = y[5 + k]; h.q = y[5 + NF]; }
    fitIn(m.fit[q], x + MAXMEM * MEMREC);
  }
}
static void seatsOut(const Memory& m) {
  for (int q = 1; q < 4; q++) {
    double* x = g_memio + (q - 1) * SEATREC; x[0] = m.n[q]; x++;
    for (int i = 0; i < m.n[q]; i++) { double* y = x + i * MEMREC; const Habit& h = m.hab[q][i]; const bool w = m.who[q][i] != 0; y[0] = w; y[1] = w ? h.kind : 0; y[2] = h.sp.hold2; y[3] = h.sp.holdTop; y[4] = h.sp.dangerN; for (int k = 0; k < NF; k++) y[5 + k] = w && (h.kind == H_S || h.kind == H_FIT) ? h.w[k] : 0; y[5 + NF] = w && h.kind == H_FIT ? h.q : 0; }
    fitOut(m.fit[q], x + MAXMEM * MEMREC);
  }
}
static void peopleOut() { g_memio[PEOPLE] = g_people.n; for (int i = 0; i < 3; i++) g_memio[PEOPLE + 1 + i] = g_people.kind[i]; fitOut(g_people.fit, g_memio + PEOPLE + 4); }
// what is known from now on, for the advice and for what follows
EXPORT(remember) void remember() {
  seatsIn(g_mem); g_memOn = false; for (int q = 1; q < 4; q++) if (g_mem.n[q] > 0) g_memOn = true; g_mem.n[0] = 0; g_mem.fit[0].n = 0;
  g_people.n = g_memio[PEOPLE]; for (int i = 0; i < 3; i++) g_people.kind[i] = g_memio[PEOPLE + 1 + i]; fitIn(g_people.fit, g_memio + PEOPLE + 4); g_peopleOn = g_people.n > 0;
}
// after a hand, its position and record set by position(): what it says about each seat, `most` ideas each (the seats' part
// and the last three numbers of mem())
EXPORT(learn) void learn(int most) { searchLearn(*S, g_got, most); seatsOut(g_got.m); for (int q = 1; q < 4; q++) g_memio[FRESH + q - 1] = g_got.fresh[q]; }
// what learn gave (of one thread, or put together from several), in mem(): taken into what remember was given; out through
// mem(), as remember takes it
EXPORT(merge) void merge() { seatsIn(g_got.m); g_got.m.n[0] = 0; for (int q = 1; q < 4; q++) g_got.fresh[q] = g_memio[FRESH + q - 1]; memoryAdd(g_mem, &g_people, g_got, SearchOpt().turn); seatsOut(g_mem); peopleOut(); }
// the others have left the table (as remember was given them): out as merge does, with nobody at the seats
EXPORT(leave) void leave() { for (int q = 1; q < 4; q++) peopleAdd(g_people, g_mem, q); memoryClear(g_mem); seatsOut(g_mem); peopleOut(); }
// more of the search's settings (search.h SearchOpt)
EXPORT(tune) void tune(double fit, double recall, double near, int gap) { S->o.fit = fit; S->o.recall = recall; S->o.near = near; S->o.gap = gap; }
static void known() { if (g_memOn) S->mem = &g_mem; if (g_peopleOn) S->people = &g_people; }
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
  searchInit(*S, (u32)seed); known();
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
  static float out[2 * MAXC]; netPlays(S->N, S->g, S->me, g_play, g_n, out, about(*S));
  for (int i = 0; i < g_n; i++) { g_io[2 * i] = (int)(out[2 * i] * 1000); g_io[2 * i + 1] = (int)(1e6 / (1 + B2_EXP(-(double)out[2 * i + 1]))); }
  return g_n;
}
// a swap game before the first play: io = [your 13 cards (2), how many ways of swapping, each: the cards given (2)]. swaps
// then deals `count` tables for each way still in (as run does for plays): the others' hands at random, each giving some
// loose low cards or none, all of it shuffled and dealt back; vals: what the hand is worth then (handWorth: points, or with
// the aim of going out first the chance of it), io: the chances of going out first added up, from io[MAXPLAY] on the
// points, both x 1000
static u64 g_mine = 0, g_gave[MAXPLAY];
EXPORT(swapSet) int swapSet(int seed, double habit) {
  g_mine = setAt(0); g_n = g_io[2] < MAXPLAY ? g_io[2] : MAXPLAY; for (int i = 0; i < g_n; i++) g_gave[i] = setAt(3 + 2 * i);
  S->o.habit = habit; S->o.stop = 0; S->o.oppTemp = 0; S->o.chains = 1; searchInit(*S, (u32)seed); S->nh = 0; known(); return g_n;
}
EXPORT(swaps) int swaps(int count, int aliveLo, int aliveHi) {
  if (count > MAXDEALS) count = MAXDEALS;
  const u64 alive = (u64)(u32)aliveLo | (u64)(u32)aliveHi << 32; Rng& r = S->r;
  double won[MAXPLAY] = {0}, pts[MAXPLAY] = {0};
  for (int d = 0; d < count; d++) {
    u8 k[39]; int n = 0; for (u64 x = ALL52 & ~g_mine; x; x &= x - 1) k[n++] = (u8)lowBit(x);
    for (int i = 38; i > 0; i--) { const int j = r.below(i + 1); const u8 t = k[i]; k[i] = k[j]; k[j] = t; }
    u64 h[4] = {g_mine, 0, 0, 0}, gave[4]; for (int i = 0; i < 39; i++) h[1 + i / 13] |= 1ull << k[i];
    for (int q = 1; q < 4; q++) gave[q] = othersSwap(h[q], r);
    const u32 mix = r.next(); S->cc = 0;
    for (int q = 1; q < 4; q++) S->who[0][q] = (i8)drawType(*S, q, S->hab[0][q], S->rec[0][q]);
    for (int i = 0; i < g_n; i++) if (alive >> i & 1) {
      u64 x[4] = {h[0], h[1], h[2], h[3]}; gave[0] = g_gave[i]; Rng m(mix); swapCards(x, gave, m);
      int cur = 0; for (int q = 0; q < 4; q++) if (x[q] & 1) cur = q;
      Game g; newGame(g, x, cur, 1); double w; const double v = handWorth(*S, g, &w); g_val[i * MAXDEALS + d] = (float)(S->o.ev ? v : w); won[i] += w; pts[i] += v;
    }
  }
  for (int i = 0; i < g_n; i++) { g_io[i] = (int)(won[i] * 1000 + 0.5); g_io[MAXPLAY + i] = (int)(pts[i] * 1000); }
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
