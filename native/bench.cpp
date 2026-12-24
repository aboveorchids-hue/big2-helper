// How good are the search's choices? Answered on a set of positions whose plays have been worked out beforehand, which
// takes a small part of the games that whole matches would need.
//   bench make <file> <positions> net=<your later plays> opp=<net of the network opponents> [deals=300]
//   (a third of them against "strangers": players of ways neither the training nor the search knows, see players.h)
//   bench test <file> <advice> [<advice> ...]          advice as in match.cpp: nn:net=... | search:net=...,deals=...
// make: positions where you had a choice (one in five of all there were, or three with hist), from games against opponents of many kinds
// (networks with some chance in their play, players of random habits). What every play is worth: the others' hands drawn from all that such opponents could
// hold after playing as they did (a chain that starts from the real hands, so each deal is as likely as it should be),
// the game played out with the real opponents' ways and the network for you.
// test: the average worth of what each advice picks, against the network's own first choice.
//   bench duel <tables> later=<net> opp=<net> [hands=12] [share=0.6] [deals=2000] [kinds=0123] <advice> <advice> ...
//   (advices against each other where they pick different plays: much less luck than whole games, see below; env TIME)
// hist=8 (make): each table's three have played so many hands with you before, and what the search learned from them (with
// fit=, recall=, lburn=, lgap= as in match.cpp) is kept with the positions, for an advice with memory=1. UNKNOWN=1 (both):
// the search does not know of the kinds saver and bully, so they stay strangers.
#define B2_TEST
#define main match_main
#include "match.cpp"
#undef main
#include <array>

struct Pos { Game g; int n, ne, kind, ses; Combo C[64]; float V[64]; Ev ev[MAXH]; i8 who[4]; Habit hab[4]; };
struct Table { Opp o[4]; bool net[4]; Net N; double temp; };   // the three others: a network with chance, or a habit player
static double probOf(const Game& g, int q, const Combo& m, Table& T, Scratch& w, List& L) {   // how likely seat q was to play m here
  const u64 mk1 = countsKey(m.set);
  auto is = [&](const Combo& c) { return c.type == m.type && countsKey(c.set) == mk1; };
  if (T.net[q]) {
    int n = fastCands(g, q, w.C); Combo ob; if (obviousC(g, q, w.C, n, ob)) return is(ob) ? 1 : 0;
    if (g.last.type != T_PASS) w.C[n++] = PASS(); if (n == 1) return is(w.C[0]) ? 1 : 0;
    netPlays(T.N, g, q, w.C, n, w.out); double b = -1e9, z = 0, p = 0; for (int i = 0; i < n; i++) b = std::max(b, (double)w.out[2 * i]);
    for (int i = 0; i < n; i++) { const double e = std::exp((w.out[2 * i] - b) / T.temp); z += e; if (is(w.C[i])) p += e; } return p / z;
  }
  if (T.o[q].kind == O_NOISY) {
    genLegal(g, q, L); if (!L.n) return m.type == T_PASS ? 1 : 0; const int nH = cnt(g, q); for (int i = 0; i < L.n; i++) if (sizeOf(L.a[i]) == nH) return is(L.a[i]) ? 1 : 0;
    int n; { Combo C[MAXC]; n = candidates(g.hand[q], L, C, MAXC - 1) + (g.last.type == T_PASS ? 0 : 1); } if (n < 2) return is(topS(g, q, L, W0, 0)) ? 1 : 0;
    const int k = std::min(3, n); double p = 0; for (int i = 0; i < k; i++) if (is(topS(g, q, L, W0, i))) p += (i ? 0 : 0.75) + 0.25 / k; return p;
  }
  if (T.o[q].kind != O_STYLE) { const Combo c = oppMove(g, q, T.o[q], L); return is(c) ? 0.97 : 0.03 / 6; }
  const Style& s = T.o[q].st; genLegal(g, q, L); if (!L.n) return m.type == T_PASS ? 1 : 0;
  const int nH = cnt(g, q); for (int i = 0; i < L.n; i++) if (sizeOf(L.a[i]) == nH) return is(L.a[i]) ? 1 : 0;
  const bool lead = g.last.type == T_PASS; if (lead && L.n == 1) return is(L.a[0]) ? 1 : 0;
  const Combo base = habitChoice(g, q, L, s.h);
  double p = (1 - s.slip) * (is(base) ? 1 : 0);
  if (s.slip > 0) p += s.slip * 0.5 * ((is(topS(g, q, L, s.w, 1)) ? 1 : 0) + (is(topS(g, q, L, s.w, 2)) ? 1 : 0));
  return lead ? p : (1 - s.lazy) * p + s.lazy * (m.type == T_PASS ? 1 : 0);
}
static Combo moveOf(const Game& g, int q, Table& T, Ctx& c, Rng& r) { return T.net[q] ? netMove(T.N, g, q, c.S->w, r, T.temp) : oppMove(g, q, T.o[q], c.L); }

static std::atomic<long> games{0}, choices{0};
static void makePart(int id, int T, int want, const Hero& me, const Hero& on, int deals, u32 seed, std::vector<Pos>& out, const Hero& how, std::vector<std::unique_ptr<Memory>>& mems) {
  const int hist0 = (int)how.num("hist", 0); g_known = getenv("UNKNOWN") != 0;
  g_split = (SplitCache*)calloc(1, sizeof(SplitCache)); std::unique_ptr<Ctx> c(new Ctx); Search& S = *c->S; Rng r(seed * 7919u + id * 104729u);
  Net M; netBind(M, me.net.m.get(), me.net.nin, me.net.w1, me.net.w2, me.net.w3); Table tb; netBind(tb.N, on.net.m.get(), on.net.nin, on.net.w1, on.net.w2, on.net.w3);
  while ((int)out.size() < want / T) {
    const int kind = r.below(3); tb.temp = kind == 2 ? 3 + 4 * r.uni() : 0.5 + 1.5 * r.uni();
    for (int q = 1; q < 4; q++) { const int z = r.below(3); tb.net[q] = kind == 0 || (kind == 2 && !z); tb.o[q] = makeOpp(kind == 2 ? (z == 1 ? O_SAVER : O_BULLY) : O_STYLE, q, r.next()); }
    if (hist0) {
      mems.emplace_back(new Memory); Memory& mem = *mems.back(); memoryClear(mem);
      for (int d = 0; d < hist0; d++) {
        u64 h[4]; dealHands(r.next(), h); int cur = 0; for (int q = 0; q < 4; q++) if (h[q] & 1) cur = q; Game g; newGame(g, h, cur, 0); std::vector<Ev> ev;
        for (int k = 0; k < 400 && g.winner < 0; k++) { const int p = g.cur; const Combo m = p ? moveOf(g, p, tb, *c, r) : netMove(M, g, 0, S.w, r, 0.7); ev.push_back({p, m.set, pc64(m.set)}); applyMove(g, m); }
        int count[4]; for (int q = 0; q < 4; q++) count[q] = cnt(g, q);
        S.N = M; S.me = 0; searchPrep(S, g.hand[0], count, ev.data(), (int)ev.size(), 0, PASS(), -1, 0, false, g.played); S.o = SearchOpt(); S.o.habit = 0.5; S.o.fit = how.num("fit", 0); S.o.recall = how.num("recall", 0.9); S.o.burn = (int)how.num("lburn", 400); S.o.gap = (int)how.num("lgap", 100); searchInit(S, r.next()); S.mem = &mem; static thread_local Learned got; searchLearn(S, got, 48); memoryAdd(mem, nullptr, got, S.o.turn);
      }
    }
    for (int hand = 0; hand < (hist0 ? 4 : 1) && (int)out.size() < want / T; hand++) {
    u64 h[4]; dealHands(r.next(), h); const bool sw = r.below(2); if (sw) swapHands(h, r.next(), 0, false);
    int cur = 0; for (int q = 0; q < 4; q++) if (h[q] & 1) cur = q;
    Game g; newGame(g, h, cur, sw); std::vector<Seen> hist; std::vector<Ev> ev; std::vector<Game> mine; std::vector<int> nh, nev;
    for (int k = 0; k < 400 && g.winner < 0; k++) {
      const int p = g.cur; Combo m;
      if (p) { m = moveOf(g, p, tb, *c, r); hist.push_back({g, m, 0}); }
      else {
        int n = fastCands(g, 0, S.w.C); Combo ob;
        if (!obviousC(g, 0, S.w.C, n, ob) && n + (g.last.type != T_PASS) > 1) { mine.push_back(g); nh.push_back((int)hist.size()); nev.push_back((int)ev.size()); }
        m = netMove(M, g, 0, S.w, r, 0.7);
      }
      ev.push_back({p, m.set, pc64(m.set)}); applyMove(g, m);
    }
    games++; choices += (long)mine.size();
    // (each choice taken with the same chance, whatever the rest of the game was like: one in five, or three with hist)
    for (int at = 0; at < (int)mine.size() && (int)out.size() < want / T; at++) { if (r.uni() > (hist0 ? 0.6 : 0.2)) continue; Pos P; P.g = mine[at]; P.kind = kind; P.ses = (int)mems.size() - 1; for (int q = 0; q < 4; q++) { P.who[q] = q && !tb.net[q]; P.hab[q] = q ? tb.o[q].st.h : Habit(); } P.ne = nev[at]; if (P.ne > MAXH) continue; for (int i = 0; i < P.ne; i++) P.ev[i] = ev[i];
    int n = fastCands(P.g, 0, S.w.C); if (P.g.last.type != T_PASS) S.w.C[n++] = PASS(); if (n > 64) continue;
    P.n = n; for (int i = 0; i < n; i++) { P.C[i] = S.w.C[i]; P.V[i] = 0; }
    const int nk = nh[at]; { u64 later[4] = {0, 0, 0, 0}; for (int k = nk - 1; k >= 0; k--) { const int q = hist[k].g.cur; later[q] |= hist[k].m.set; hist[k].later = later[q]; } }
    // the chain over the others' hands, from the real ones
    auto lik = [&](int q, u64 H) { double s = 0; for (int k = 0; k < nk; k++) if (hist[k].g.cur == q) { Game t = hist[k].g; t.hand[q] = H | hist[k].later; const double p = probOf(t, q, hist[k].m, tb, S.w, c->L); if (p <= 0) return -1e18; s += std::log(p); } return s; };
    u64 H[4]; double lw[4]; for (int q = 1; q < 4; q++) { H[q] = P.g.hand[q]; lw[q] = lik(q, H[q]); }
    for (int d = 0; d < deals; d++) {
      for (int t = 0; t < 12; t++) {
        const int a = 1 + r.below(3), b = 1 + (a - 1 + 1 + r.below(2)) % 3; if (!H[a] || !H[b]) continue;
        const int u = r.below(10); int k = std::min({u < 6 ? 1 : u < 9 ? 2 : 3, pc64(H[a]), pc64(H[b])}); u64 xa = 0, xb = 0;
        for (int i = 0; i < k; i++) { u64 z = H[a] & ~xa; for (int j = r.below(pc64(z)); j > 0; j--) z &= z - 1; xa |= z & -z; z = H[b] & ~xb; for (int j = r.below(pc64(z)); j > 0; j--) z &= z - 1; xb |= z & -z; }
        const u64 na = (H[a] & ~xa) | xb, nb = (H[b] & ~xb) | xa; const double lu = std::log((r.next() + 1.0) / 4294967297.0), la = lik(a, na);
        if (la + 0 - lw[a] - lw[b] < lu) continue; const double lb = lik(b, nb); if (la + lb - lw[a] - lw[b] < lu) continue;
        H[a] = na; H[b] = nb; lw[a] = la; lw[b] = lb;
      }
      Game base = P.g; for (int q = 1; q < 4; q++) base.hand[q] = H[q];
      const u32 rs = r.next();
      for (int i = 0; i < n; i++) { Game x = base; applyMove(x, P.C[i]); Rng rr(rs); for (int q = 1; q < 4; q++) tb.o[q].r = Rng(rs + q); for (int k = 0; k < 400 && x.winner < 0; k++) applyMove(x, x.cur ? moveOf(x, x.cur, tb, *c, rr) : netMove(M, x, 0, S.w, rr, 0)); P.V[i] += (float)(pointsFor(x, 0) / deals); }
    }
    out.push_back(P);
    }
    }
  }
}
// ---- duel: advices against each other, looked at only where they pick different plays ----
// Tables of three players of a kind, so many hands each with you, every advice learning of them as it goes. At some of your
// choices each advice is asked; where they differ, their plays are played out on the same deals (the others' hands drawn as
// `make` does, their real ways, the network `later` for you). The gain a decision times your choices a game is about what
// whole games would show, with a small part of the luck.
struct Tell { int table, kind, hand; std::vector<float> d, e; std::vector<char> other; std::string what; };
static std::string text(u64 s) { std::string t; for (u64 x = s; x; x &= x - 1) { const int b = lowBit(x); if (!t.empty()) t += ' '; t += "3456789TJQKA2"[b >> 2]; t += "cdhs"[b & 3]; } return t.empty() ? "PASS" : t; }
static std::string learnKey(const Hero& h) { std::string k; for (const char* x : {"net", "fit", "habit", "recall", "step", "lburn", "lgap"}) { auto i = h.o.find(x); k += (i == h.o.end() ? "" : i->second) + "|"; } return k; }
// calib: for the plays the search compares at a choice: what the network says (points, win), what each advice's simulated
// games say (the average of each half of them; the first advice: also what the network says at your next choices in them) and
// what the play is really worth (as in duel) -> <file>, a line a play, for finding out how much each should count and which
// way of taking the others for something comes closest to the truth.
//   bench calib <tables> later=<net> opp=<net> out=<file> search:net=...,deals=400 [search:...] [hands= share= kinds= truth=200]
struct Calib { FILE* f; std::mutex mu; std::atomic<long> n{0}; int truth; };
static Calib g_calib;
static void calibChoice(const std::vector<Hero>& H, const std::vector<std::unique_ptr<Memory>>& mem, const std::vector<int>& group, const Game& g, Ctx& c, u32 s1, const Net& LN, const float* off, Table& tb, const std::vector<Seen>& hist, int table, int kind, int hand) {
  Search& S = *c.S; Combo C[MAXC]; float out[2 * MAXC]; std::vector<Combo> P; std::vector<double> Q, W; int K = 0; const int nh = (int)H.size(); std::vector<std::vector<std::array<double, 2>>> Y(nh); std::vector<std::array<double, NZ>> Z;
  std::vector<double> x, r1, r2, v1, v2, V;
  for (int a = 0; a < nh; a++) {
    c.mem = group[a] >= 0 ? mem[group[a]].get() : nullptr; Info info; Hero h0 = H[a]; h0.o["deals"] = "0"; searchPick(h0, g, c, s1, info);   // (sets the position)
    if (!a) {
      int n = fastCands(g, 0, C); if (g.last.type != T_PASS) C[n++] = PASS(); netPlays(S.N, g, 0, C, n, out, about(S));
      std::vector<int> ord(n); for (int i = 0; i < n; i++) ord[i] = i; std::stable_sort(ord.begin(), ord.end(), [&](int a, int b) { return out[2 * a] > out[2 * b]; }); K = std::min(n, (int)H[a].num("cand", 8));
      for (int i = 0; i < K; i++) { Combo m = C[ord[i]]; float v[2] = {out[2 * ord[i]], out[2 * ord[i] + 1]}; if (m.type != T_PASS) { const Combo b = bestSuits(S.N, g, 0, m, v, about(S)); if (!same(b, m)) m = b; else v[0] = out[2 * ord[i]]; } P.push_back(m); Q.push_back(v[0]); W.push_back(1 / (1 + std::exp(-out[2 * ord[i] + 1]))); }
      x.assign(K, 0); r1 = r2 = v1 = v2 = V = x; Z.resize(K); for (auto& e : Z) e.fill(0);
    }
    const int mx = (int)H[a].num("deals", 400); Y[a].assign(K, {0, 0}); float z[NZ];
    for (int d = 0; d < mx; d++) { Game base; nextDeal(S, base); for (int i = 0; i < K; i++) { Game y = base; applyMove(y, P[i]); x[i] = playOutNet(S, y, z); Y[a][i][d * 2 / mx] += x[i] * 2 / mx; if (!a) for (int k = 0; k < NZ; k++) Z[i][k] += (double)z[k] / mx; } if (!a) for (int i = 0; i < K; i++) { const double e = x[i] - x[0]; r1[i] += e / mx; r2[i] += e * e / mx; } }
  }
  std::vector<Seen> hs = hist; { u64 l4[4] = {0, 0, 0, 0}; for (int i = (int)hs.size() - 1; i >= 0; i--) { const int q = hs[i].g.cur; l4[q] |= hs[i].m.set; hs[i].later = l4[q]; } }
  Rng r(s1 ^ 0x9e3779b9u); Scratch& w = S.w; const Table keep = tb; const int T = g_calib.truth;
  auto lik = [&](int q, u64 X) { double s = 0; for (auto& e : hs) if (e.g.cur == q) { Game y = e.g; y.hand[q] = X | e.later; const double pr = probOf(y, q, e.m, tb, w, c.L); if (pr <= 0) return -1e18; s += std::log(pr); } return s; };
  u64 X[4]; double lw[4]; for (int q = 1; q < 4; q++) { X[q] = g.hand[q]; lw[q] = lik(q, X[q]); }
  for (int d = 0; d < T; d++) {
    for (int z = 0; z < 20; z++) {
      const int a = 1 + r.below(3), b = 1 + (a - 1 + 1 + r.below(2)) % 3; if (!X[a] || !X[b]) continue; const int u = r.below(10), kk = std::min({u < 6 ? 1 : u < 9 ? 2 : 3, pc64(X[a]), pc64(X[b])}); u64 xa = 0, xb = 0;
      for (int i = 0; i < kk; i++) { u64 y = X[a] & ~xa; for (int j = r.below(pc64(y)); j > 0; j--) y &= y - 1; xa |= y & -y; y = X[b] & ~xb; for (int j = r.below(pc64(y)); j > 0; j--) y &= y - 1; xb |= y & -y; }
      const u64 na = (X[a] & ~xa) | xb, nb = (X[b] & ~xb) | xa; const double lu = std::log((r.next() + 1.0) / 4294967297.0), la = lik(a, na); if (la - lw[a] - lw[b] < lu) continue; const double lb = lik(b, nb); if (la + lb - lw[a] - lw[b] < lu) continue; X[a] = na; X[b] = nb; lw[a] = la; lw[b] = lb;
    }
    Game base = g; for (int q = 1; q < 4; q++) base.hand[q] = X[q]; const u32 rs = r.next();
    for (int i = 0; i < K; i++) { Game y = base; applyMove(y, P[i]); Rng rr(rs); for (int q = 1; q < 4; q++) tb.o[q].r = Rng(rs + q); for (int k = 0; k < 400 && y.winner < 0; k++) applyMove(y, y.cur ? moveOf(y, y.cur, tb, c, rr) : netMove(LN, y, 0, w, rr, 0, 1, 0, off)); x[i] = pointsFor(y, 0); V[i] += x[i] / T; }
    for (int i = 0; i < K; i++) { const double e = x[i] - x[0]; v1[i] += e / T; v2[i] += e * e / T; }
  }
  tb = keep; const long id = g_calib.n++; const u64 mine = g.hand[0]; std::lock_guard<std::mutex> l(g_calib.mu);
  for (int i = 0; i < K; i++) {
    fprintf(g_calib.f, "%ld %d %d %d %d %d %d %d %d %d %d %d %.3f %.4f %.3f %.3f %.3f", id, table, kind, hand, g.swap, cnt(g, 0), minOpp(g, 0), g.last.type == T_PASS ? 0 : sizeOf(g.last), i, (int)P[i].type, P[i].type == T_PASS ? 0 : sizeOf(P[i]), P[i].type == T_PASS || keepsWhole(mine, P[i]) ? 1 : 0, Q[i], W[i], std::sqrt(std::max(0.0, r2[i] - r1[i] * r1[i])), V[i], std::sqrt(std::max(0.0, v2[i] - v1[i] * v1[i])));
    for (double e : Z[i]) fprintf(g_calib.f, " %.3f", e); for (int a = 0; a < nh; a++) fprintf(g_calib.f, " %.3f %.3f", Y[a][i][0], Y[a][i][1]); fprintf(g_calib.f, "\n");
  }
}
static bool dump = false;   // (env DUMP=<file>: every choice where they differed, the biggest differences first)
static void duelTable(int t, u32 seed, const std::vector<Hero>& H, const Hero& later, const Hero& on, int hands, double share, int deals, const std::string& kinds, Ctx& c, Search& LS, std::vector<std::unique_ptr<Memory>>& mem, const std::vector<int>& group, const std::vector<const Hero*>& learner, std::vector<Tell>& out, std::vector<Info>& in, long& ch, long& gm) {
  Rng r(seed * 7919u + (u32)t * 104729u); const int kind = kinds[t % kinds.size()] - '0'; Table tb; netBind(tb.N, on.net.m.get(), on.net.nin, on.net.w1, on.net.w2, on.net.w3); tb.temp = kind == 2 ? 3 + 4 * r.uni() : 0.5 + 1.5 * r.uni();
  i8 fw[4] = {0, 0, 0, 0}; Habit fh[4];
  for (int q = 1; q < 4; q++) {
    const int z = r.below(3), e = r.below(5); tb.net[q] = kind == 0 || (kind == 2 && !z); static const int easy[5] = {O_SMART, O_S, O_NOISY, O_GREEDY, O_RULE};
    tb.o[q] = makeOpp(kind == 3 ? easy[e] : kind == 2 ? (z == 1 ? O_SAVER : O_BULLY) : O_STYLE, q, r.next()); fw[q] = !tb.net[q]; fh[q] = tb.o[q].st.h;
    if (kind == 3) { fh[q].kind = e == 0 ? H_SMART : e < 3 ? H_S : e == 3 ? H_GREEDY : H_RULE; fh[q].sp = SMART0; for (int k = 0; k < NF; k++) fh[q].w[k] = W0[k]; }
  }
  Net LN; netBind(LN, later.net.m.get(), later.net.nin, later.net.w1, later.net.w2, later.net.w3); for (auto& m : mem) memoryClear(*m);
  for (int hand = 0; hand < hands; hand++) {
    u64 h[4]; dealHands(r.next(), h); const bool sw = r.below(2); if (sw) swapHands(h, r.next(), 0, false);
    int cur = 0; for (int q = 0; q < 4; q++) if (h[q] & 1) cur = q; Game g; newGame(g, h, cur, sw); std::vector<Seen> hist; c.ev.clear();
    LS.N = LN; LS.me = 0; searchInit(LS, 1); LS.o.fit = later.num("fit", 0); LS.o.habit = later.num("habit", 0); LS.mem = mem.back().get(); const float* off = about(LS);
    for (int k = 0; k < 400 && g.winner < 0; k++) {
      const int p = g.cur; Combo m;
      if (p) { m = moveOf(g, p, tb, c, r); hist.push_back({g, m, 0}); }
      else {
        Combo C[MAXC], ob; const int n = fastCands(g, 0, C);
        if (!obviousC(g, 0, C, n, ob) && n + (g.last.type != T_PASS) > 1) {
          ch++; const bool take = r.uni() < share; const u32 s1 = r.next();
          if (take && g_calib.f) { c.fixWho = fw; c.fixHab = fh; calibChoice(H, mem, group, g, c, s1, LN, off, tb, hist, t, kind, hand); }
          else if (take) {
            std::vector<Combo> D; std::vector<int> at(H.size()); c.fixWho = fw; c.fixHab = fh;
            c.passes.clear(); { Combo last = PASS(); for (const Ev& e : c.ev) if (e.n) classify(e.set, last); else if (e.seat) c.passes.push_back({e.seat, last}); }
            for (size_t a = 0; a < H.size(); a++) {
              c.mem = group[a] >= 0 ? mem[group[a]].get() : nullptr; const auto t0 = std::chrono::steady_clock::now(); const Combo x = heroMove(H[a], g, c, s1, in[a]); in[a].ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
              int j = -1; for (int i = 0; i < (int)D.size(); i++) if (same(D[i], x)) j = i; if (j < 0) { j = (int)D.size(); D.push_back(x); } at[a] = j;
            }
            Tell T; T.table = t; T.kind = kind; T.hand = hand; T.d.assign(H.size(), 0); T.other.assign(H.size(), 0);
            if (D.size() > 1) {
              std::vector<double> V(D.size(), 0), one(D.size(), 0); std::vector<Seen> hs = hist; u64 later4[4] = {0, 0, 0, 0}; for (int i = (int)hs.size() - 1; i >= 0; i--) { const int q = hs[i].g.cur; later4[q] |= hs[i].m.set; hs[i].later = later4[q]; }
              Rng r2(s1 ^ 0x9e3779b9u); Scratch& w = c.S->w; const Table keep = tb;
              auto lik = [&](int q, u64 X) { double s = 0; for (auto& e : hs) if (e.g.cur == q) { Game y = e.g; y.hand[q] = X | e.later; const double pr = probOf(y, q, e.m, tb, w, c.L); if (pr <= 0) return -1e18; s += std::log(pr); } return s; };
              u64 X[4]; double lw[4]; for (int q = 1; q < 4; q++) { X[q] = g.hand[q]; lw[q] = lik(q, X[q]); }
              // (as many deals as it takes to know every difference to 0.4 points or so, 200 to `deals`)
              std::vector<double> s1v(D.size(), 0), s2v(D.size(), 0); int d = 0;
              auto sure = [&] { for (size_t i = 0; i < D.size(); i++) if ((int)i != at[0]) { const double md = s1v[i] / d; if ((s2v[i] / d - md * md) / d > 0.4 * 0.4) return false; } return true; };
              for (; d < deals && !(d >= 200 && d % 100 == 0 && sure()); d++) {
                for (int z = 0; z < 5; z++) {
                  const int a = 1 + r2.below(3), b = 1 + (a - 1 + 1 + r2.below(2)) % 3; if (!X[a] || !X[b]) continue;
                  const int u = r2.below(10); int kk = std::min({u < 6 ? 1 : u < 9 ? 2 : 3, pc64(X[a]), pc64(X[b])}); u64 xa = 0, xb = 0;
                  for (int i = 0; i < kk; i++) { u64 y = X[a] & ~xa; for (int j = r2.below(pc64(y)); j > 0; j--) y &= y - 1; xa |= y & -y; y = X[b] & ~xb; for (int j = r2.below(pc64(y)); j > 0; j--) y &= y - 1; xb |= y & -y; }
                  const u64 na = (X[a] & ~xa) | xb, nb = (X[b] & ~xb) | xa; const double lu = std::log((r2.next() + 1.0) / 4294967297.0), la = lik(a, na);
                  if (la - lw[a] - lw[b] < lu) continue; const double lb = lik(b, nb); if (la + lb - lw[a] - lw[b] < lu) continue;
                  X[a] = na; X[b] = nb; lw[a] = la; lw[b] = lb;
                }
                Game base = g; for (int q = 1; q < 4; q++) base.hand[q] = X[q]; const u32 rs = r2.next();
                for (size_t i = 0; i < D.size(); i++) { Game x = base; applyMove(x, D[i]); Rng rr(rs); for (int q = 1; q < 4; q++) tb.o[q].r = Rng(rs + q); for (int k2 = 0; k2 < 400 && x.winner < 0; k2++) applyMove(x, x.cur ? moveOf(x, x.cur, tb, c, rr) : netMove(LN, x, 0, w, rr, 0, 1, 0, off)); one[i] = pointsFor(x, 0); V[i] += one[i]; }
                for (size_t i = 0; i < D.size(); i++) { const double y = one[i] - one[at[0]]; s1v[i] += y; s2v[i] += y * y; }
              }
              tb = keep; T.e.assign(H.size(), 0); for (size_t a = 1; a < H.size(); a++) { const int i = at[a]; T.d[a] = (float)(s1v[i] / d); T.e[a] = (float)std::sqrt(std::max(0.0, s2v[i] / d - T.d[a] * T.d[a]) / d); T.other[a] = i != at[0]; }
              if (dump) { char t[200]; snprintf(t, 200, "table %d kind %d hand %d%s  left %d/%d %d %d  deals %d  hand [", T.table, kind, hand, g.swap ? " swap" : "", cnt(g, 0), cnt(g, 1), cnt(g, 2), cnt(g, 3), d); T.what = t + text(g.hand[0]) + "]  table [" + (g.last.type == T_PASS ? "-" : text(g.last.set) + " by " + (char)('0' + g.lastP)) + "]"; for (size_t a = 0; a < H.size(); a++) { snprintf(t, 200, "  %zu: %s (%+.1f)", a, text(D[at[a]].set).c_str(), V[at[a]] / d); T.what += t; } }
            }
            out.push_back(T);
          }
        }
        m = netMove(LN, g, 0, c.S->w, r, 0.7, 1, 0, off);
      }
      c.ev.push_back({p, m.set, pc64(m.set)}); applyMove(g, m);
    }
    gm++; if (hand + 1 < hands) for (size_t i = 0; i < mem.size(); i++) { c.mem = mem[i].get(); learnHand(*learner[i], g, c, r.next()); }
  }
}
static int duel(int argc, char** argv) {
  std::vector<Hero> H; std::map<std::string, std::string> a; for (int i = 3; i < argc; i++) { std::string s = argv[i]; const size_t e = s.find('='), c = s.find(':'); if (e != std::string::npos && (c == std::string::npos || e < c)) a[s.substr(0, e)] = s.substr(e + 1); else H.push_back(parse(s)); }
  dump = getenv("DUMP") != 0; if (a.count("out")) { g_calib.f = fopen(a["out"].c_str(), "w"); g_calib.truth = a.count("truth") ? atoi(a["truth"].c_str()) : 200; }
  const int tables = atoi(argv[2]), hands = a.count("hands") ? atoi(a["hands"].c_str()) : 12, deals = a.count("deals") ? atoi(a["deals"].c_str()) : 2000; const double share = a.count("share") ? atof(a["share"].c_str()) : 0.6, limit = getenv("TIME") ? atof(getenv("TIME")) : 1e18; const std::string kinds = a.count("kinds") ? a["kinds"] : "0123"; const u32 seed = getenv("SEED") ? atoi(getenv("SEED")) : 1;
  const Hero later = parse("nn:net=" + a["later"] + ",fit=0.2,habit=0.5"), on = parse("nn:net=" + a["opp"]);
  std::vector<const Hero*> learner; std::vector<int> group(H.size(), -1); for (size_t i = 0; i < H.size(); i++) if (H[i].num("memory", 0) > 0) { for (size_t j = 0; j < learner.size(); j++) if (learnKey(*learner[j]) == learnKey(H[i])) group[i] = (int)j; if (group[i] < 0) { group[i] = (int)learner.size(); learner.push_back(&H[i]); } }
  { int j = -1; for (size_t i = 0; i < learner.size(); i++) if (learnKey(*learner[i]) == learnKey(later)) j = (int)i; if (j >= 0) { std::swap(learner[j], learner.back()); const int e = (int)learner.size() - 1; for (int& g : group) g = g == j ? e : g == e ? j : g; } else learner.push_back(&later); }   // (the last: the one for your later plays)
  const int T = getenv("JOBS") ? atoi(getenv("JOBS")) : (int)std::thread::hardware_concurrency(); std::vector<std::thread> th; std::atomic<int> next{0}; std::mutex mu; std::vector<Tell> all; std::vector<Info> I(H.size()); long ch = 0, gm = 0; const auto t0 = std::chrono::steady_clock::now();
  for (int k = 0; k < T; k++) th.emplace_back([&] {
    g_split = (SplitCache*)calloc(1, sizeof(SplitCache)); g_known = getenv("UNKNOWN") != 0; std::unique_ptr<Ctx> c(new Ctx); std::unique_ptr<Search> LS(new Search); std::vector<std::unique_ptr<Memory>> mem; for (size_t i = 0; i < learner.size(); i++) mem.emplace_back(new Memory); std::vector<Info> in(H.size()); std::vector<Tell> out; long c1 = 0, g1 = 0;
    for (int t; (t = next++) < tables && std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() < limit; ) duelTable(t, seed, H, later, on, hands, share, deals, kinds, *c, *LS, mem, group, learner, out, in, c1, g1);
    std::lock_guard<std::mutex> l(mu); all.insert(all.end(), out.begin(), out.end()); for (size_t i = 0; i < H.size(); i++) { I[i].deals += in[i].deals; I[i].dec += in[i].dec; I[i].ms += in[i].ms; } ch += c1; gm += g1;
  });
  for (auto& t : th) t.join();
  if (g_calib.f) { fclose(g_calib.f); printf("%ld choices, %.2f choices a game\n", (long)g_calib.n, (double)ch / std::max(1l, gm)); return 0; }
  const double per = (double)ch / std::max(1l, gm); printf("%zu choices at %d tables, %.2f choices a game, %.0f s; gain over the first in points a game (what it gains a choice x that)\n", all.size(), std::min(tables, next.load()), per, std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
  auto line = [&](size_t a, auto use) { std::map<int, std::pair<double, int>> by; long n = 0; double m = 0; for (auto& x : all) if (use(x)) { auto& b = by[x.table]; b.first += x.d[a]; b.second++; m += x.d[a]; n++; } if (!n) return std::string("-"); m /= n; double s = 0; for (auto& b : by) { const double e = b.second.first - m * b.second.second; s += e * e; } char t[64]; snprintf(t, 64, "%+.3f±%.3f", m * per, std::sqrt(s) / n * per); return std::string(t); };
  if (dump) { FILE* f = fopen(getenv("DUMP"), "w"); std::vector<const Tell*> v; for (auto& x : all) if (!x.what.empty()) v.push_back(&x); std::sort(v.begin(), v.end(), [](const Tell* a, const Tell* b) { return std::fabs(a->d[1]) > std::fabs(b->d[1]); }); for (auto x : v) { for (size_t a = 1; a < H.size(); a++) fprintf(f, "%+.2f(%.2f) ", x->d[a], x->e[a]); fprintf(f, " %s\n", x->what.c_str()); } fclose(f); }
  for (size_t a = 0; a < H.size(); a++) {
    std::string nm = H[a].spec; for (size_t q; (q = nm.find("/tmp/")) != std::string::npos; ) { const size_t e = nm.find_last_of('/', nm.find(',', q)); nm = nm.substr(0, q) + nm.substr(e + 1); }
    long df = 0; for (auto& x : all) df += x.other[a];
    printf("%-78s %s  other %.1f%%  %.0f ms, %.0f deals", nm.c_str(), a ? line(a, [](const Tell&) { return true; }).c_str() : "(first)", 100.0 * df / std::max<size_t>(1, all.size()), I[a].ms / std::max<size_t>(1, all.size()), I[a].dec ? (double)I[a].deals / I[a].dec : 0);
    if (a) { const char* kn[4] = {"networks", "habits", "strangers", "simple"}; printf("\n    "); for (int k = 0; k < 4; k++) if (kinds.find((char)('0' + k)) != std::string::npos) printf("%s %s  ", kn[k], line(a, [&](const Tell& x) { return x.kind == k; }).c_str()); printf("| hand 1 %s, 2-4 %s, 5-8 %s, 9 on %s", line(a, [](const Tell& x) { return x.hand == 0; }).c_str(), line(a, [](const Tell& x) { return x.hand > 0 && x.hand < 4; }).c_str(), line(a, [](const Tell& x) { return x.hand > 3 && x.hand < 8; }).c_str(), line(a, [](const Tell& x) { return x.hand > 7; }).c_str()); }
    printf("\n");
  }
  return 0;
}
int main(int argc, char** argv) {
  if (argc > 4 && (!strcmp(argv[1], "duel") || !strcmp(argv[1], "calib"))) return duel(argc, argv);
  if (argc < 4) { fprintf(stderr, "bench make <file> <positions> net= opp= | bench test <file> <advice> ...\n"); return 1; }
  const int T = getenv("JOBS") ? atoi(getenv("JOBS")) : (int)std::thread::hardware_concurrency(); std::vector<std::thread> th;
  if (!strcmp(argv[1], "make")) {
    std::map<std::string, std::string> a; for (int i = 4; i < argc; i++) { std::string s = argv[i]; size_t e = s.find('='); a[s.substr(0, e)] = s.substr(e + 1); }
    std::string all = "x:"; for (int i = 4; i < argc; i++) all += std::string(i > 4 ? "," : "") + argv[i]; all.replace(all.find("net="), 4, "nt="); const Hero me = parse("nn:net=" + a["net"]), on = parse("nn:net=" + a["opp"]), how = parse(all); const int want = atoi(argv[3]), deals = a.count("deals") ? atoi(a["deals"].c_str()) : 300; const u32 seed = getenv("SEED") ? atoi(getenv("SEED")) : 1;
    std::vector<std::vector<Pos>> out(T); std::vector<std::vector<std::unique_ptr<Memory>>> mems(T); for (int t = 0; t < T; t++) th.emplace_back([&, t] { makePart(t, T, want, me, on, deals, seed, out[t], how, mems[t]); }); for (auto& t : th) t.join();
    FILE* f = fopen(argv[2], "wb"); int n = 0, sz = sizeof(Pos); int nm = 0; for (int t = 0; t < T; t++) { n += (int)out[t].size(); for (auto& p : out[t]) p.ses += nm; nm += (int)mems[t].size(); } fwrite(&n, 4, 1, f); fwrite(&sz, 4, 1, f); for (auto& o : out) for (auto& p : o) fwrite(&p, sizeof(Pos), 1, f); fwrite(&nm, 4, 1, f); for (auto& m : mems) for (auto& x : m) fwrite(x.get(), sizeof(Memory), 1, f); fclose(f); printf("%d positions; you have %.2f choices a game\n", n, (double)choices / games); return 0;
  }
  FILE* f = fopen(argv[2], "rb"); int n, sz; if (!f || fread(&n, 4, 1, f) != 1 || fread(&sz, 4, 1, f) != 1 || sz != (int)sizeof(Pos)) { fprintf(stderr, "bad set\n"); return 1; }
  std::vector<Pos> P(n); if (fread(P.data(), sizeof(Pos), n, f) != (size_t)n) return 1; int nm = 0; std::vector<Memory> mems; if (fread(&nm, 4, 1, f) == 1 && nm > 0) { mems.resize(nm); if (fread(mems.data(), sizeof(Memory), nm, f) != (size_t)nm) return 1; } fclose(f);
  std::vector<Hero> H; H.push_back(parse(argv[3])); { Hero b = H[0]; b.name = "nn"; b.spec = "nn"; b.o.erase("suits"); H.insert(H.begin(), b); } for (int i = 4; i < argc; i++) H.push_back(parse(argv[i]));
  if (getenv("N")) n = std::min(n, atoi(getenv("N"))); std::vector<std::vector<float>> R(H.size(), std::vector<float>(n)); std::vector<Info> I(H.size()); std::mutex mu; std::atomic<int> next{0};
  // KEEP=<folder>: what each advice picked is kept there, and taken from there when asked for again
  const char* keep = getenv("KEEP"); std::vector<char> had(H.size(), 0);
  auto keepName = [&](size_t h) { std::string k = std::string(argv[2]) + " " + H[h].spec; if (H[h].spec == "nn") k += H[1].spec.substr(H[1].spec.find("net=")).substr(0, H[1].spec.substr(H[1].spec.find("net=")).find(',')); for (auto& x : k) if (!isalnum((unsigned char)x) && x != '=' && x != '.' && x != ',') x = '_'; return std::string(keep) + "/" + (k.size() > 200 ? k.substr(k.size() - 200) : k); };
  if (keep) for (size_t h = 0; h < H.size(); h++) { FILE* f = fopen(keepName(h).c_str(), "rb"); if (!f) continue; double ms; if (fread(&ms, 8, 1, f) == 1 && fread(R[h].data(), 4, n, f) == (size_t)n) { had[h] = 1; I[h].ms = ms * n; } fclose(f); }
  for (int t = 0; t < T; t++) th.emplace_back([&] {
    g_split = (SplitCache*)calloc(1, sizeof(SplitCache)); std::unique_ptr<Ctx> c(new Ctx); std::vector<Info> in(H.size());
    g_known = getenv("UNKNOWN") != 0;
    for (int i; (i = next++) < n; ) for (size_t h = 0; h < H.size(); h++) if (!had[h]) {
      c->mem = H[h].num("memory", 0) > 0 && !mems.empty() ? &mems[P[i].ses] : nullptr;
      c->ev.assign(P[i].ev, P[i].ev + P[i].ne);
      { c->passes.clear(); Combo last = PASS(); for (const Ev& e : c->ev) if (e.n) classify(e.set, last); else if (e.seat) c->passes.push_back({e.seat, last}); }   /* for b37 */ c->fixWho = P[i].who; c->fixHab = P[i].hab; const auto a = std::chrono::steady_clock::now(); const Combo m = heroMove(H[h], P[i].g, *c, 1000u + i, in[h]); in[h].ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a).count();
      int k = -1; for (int j = 0; j < P[i].n; j++) if (same(P[i].C[j], m)) k = j; if (k < 0) for (int j = 0; j < P[i].n; j++) if (P[i].C[j].type == m.type && countsKey(P[i].C[j].set) == countsKey(m.set)) k = j; R[h][i] = k < 0 ? -99 : P[i].V[k];
    }
    std::lock_guard<std::mutex> l(mu); for (size_t h = 0; h < H.size(); h++) { I[h].deals += in[h].deals; I[h].dec += in[h].dec; I[h].ms += in[h].ms; }
  });
  for (auto& t : th) t.join();
  if (keep) for (size_t h = 0; h < H.size(); h++) if (!had[h]) { FILE* f = fopen(keepName(h).c_str(), "wb"); const double ms = I[h].ms / n; if (f) { fwrite(&ms, 8, 1, f); fwrite(R[h].data(), 4, n, f); fclose(f); } }
  double best = 0; for (int i = 0; i < n; i++) best += *std::max_element(P[i].V, P[i].V + P[i].n) / n;
  double b0 = 0; for (int i = 0; i < n; i++) b0 += R[0][i] / n; printf("%d positions; the best play each time would gain %+.3f a decision over the network's first choice (part of it luck in working them out)\n", n, best - b0);
  for (size_t h = 1; h < H.size(); h++) {
    double m[4] = {0, 0, 0, 0}, s = 0, k[4] = {0, 0, 0, 0}, sq[4] = {0, 0, 0, 0}; int diff = 0; for (int i = 0; i < n; i++) { const double d = R[h][i] - R[0][i]; m[3] += d; s += d * d; k[3]++; m[P[i].kind] += d; sq[P[i].kind] += d * d; k[P[i].kind]++; if (d) diff++; }
    const double a = m[3] / n, se = std::sqrt((s / n - a * a) / n); std::string nm = H[h].spec; const size_t q = nm.find("net="); if (q != std::string::npos) { const size_t e = nm.find(',', q); nm = nm.substr(0, q) + (e == std::string::npos ? "" : nm.substr(e + 1)); }
    auto e = [&](int j) { const double x = m[j] / std::max(1.0, k[j]); return std::sqrt((sq[j] / std::max(1.0, k[j]) - x * x) / std::max(1.0, k[j])); };
    printf("%-52s %+.3f ± %.3f a decision (networks %+.2f±%.2f, habits %+.2f±%.2f, strangers %+.2f±%.2f)  other %.0f%%  %.0f ms", nm.c_str(), a, se, m[0] / k[0], e(0), m[1] / k[1], e(1), m[2] / std::max(1.0, k[2]), e(2), 100.0 * diff / n, I[h].ms / n);
    if (h > 1) {   // against the first advice, on the same positions
      double v[4] = {0, 0, 0, 0}, v2[4] = {0, 0, 0, 0}; for (int i = 0; i < n; i++) { const double d = R[h][i] - R[1][i]; v[3] += d; v2[3] += d * d; v[P[i].kind] += d; v2[P[i].kind] += d * d; }
      printf("   vs first"); const char* nm3[4] = {" n", " h", " s", ""}; for (int j : {3, 0, 1, 2}) { const double c = std::max(1.0, k[j]), x = v[j] / c; printf("%s %+.3f±%.3f", nm3[j], x, std::sqrt((v2[j] / c - x * x) / c)); }
    }
    printf("\n"); fflush(stdout);
  }
}
