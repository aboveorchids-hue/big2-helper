// Whole games with you (seat 0) played by one kind of advice against three opponents of a kind, every kind of advice on
// the same deals (each deal four times, you getting each hand once), as test/match.js but native:
//   match <deals> <opponents> <you> [<you> ...]        env: SEED, JOBS, SWAP=1
//   opponents: smart s mix noisy greedy pimc rule auto style, or nn:<net file> (three seats of a network)
//   you: smart | s | b37[:max=600] | nn:net=<file> | search:net=<file>[,deals=200,cand=8,beta=1,temp=2,slip=.15,prior=60,...]
// Prints points per game (± standard error over deals), how often you go out first, and the difference from the first.
#define B2_TLS thread_local
#include "players.h"
#include "search.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <atomic>

struct NetFile { std::shared_ptr<float> m; int w1, w2, w3; };
static NetFile loadNet(const std::string& path) {
  static std::map<std::string, NetFile> seen; static std::mutex mu; std::lock_guard<std::mutex> l(mu);
  auto it = seen.find(path); if (it != seen.end()) return it->second;
  FILE* f = fopen(path.c_str(), "rb"); int h[6];
  if (!f || fread(h, 4, 6, f) != 6 || h[0] != 0x32473243 || h[1] != NIN) { fprintf(stderr, "bad net %s\n", path.c_str()); exit(1); }
  const size_t n = netSize(h[2], h[3], h[4]); float* m = (float*)aligned_alloc(64, (n * 4 + 127) / 64 * 64);
  if (fread(m, 4, n, f) != n) { fprintf(stderr, "short net %s\n", path.c_str()); exit(1); } fclose(f);
  NetFile r{std::shared_ptr<float>(m, free), h[2], h[3], h[4]}; seen[path] = r; return r;
}
struct Hero { std::string name, spec; std::map<std::string, std::string> o; double num(const char* k, double d) const { auto i = o.find(k); return i == o.end() ? d : atof(i->second.c_str()); } NetFile net, net2; };
static Hero parse(const std::string& s) {
  Hero h; h.spec = s; size_t c = s.find(':'); h.name = s.substr(0, c);
  if (c != std::string::npos) { std::string r = s.substr(c + 1); size_t a = 0; while (a < r.size()) { size_t e = r.find(',', a); if (e == std::string::npos) e = r.size(); std::string kv = r.substr(a, e - a); size_t q = kv.find('='); h.o[kv.substr(0, q)] = q == std::string::npos ? "1" : kv.substr(q + 1); a = e + 1; } }
  if (h.o.count("net")) h.net = loadNet(h.o["net"]);
  return h;
}
struct Info { long deals = 0, dec = 0; double ms = 0; };
struct Ctx { List L; std::unique_ptr<Search> S{new Search}; std::vector<PassRec> passes; std::vector<Seen> hist; };

// the search's advice: racing as pool.js does (deals in batches, a play dropped once clearly behind), the network's own
// values counted as `prior` deals
static Combo searchPick(const Hero& h, const Game& g, Ctx& c, u32 seed, Info& info) {
  Search& S = *c.S; netBind(S.N, h.net.m.get(), h.net.w1, h.net.w2, h.net.w3);
  S.g = g; S.me = 0; S.nh = 0;
  S.o.temp = h.num("temp", 2); S.o.slip = h.num("slip", 0.15); S.o.beta = h.num("beta", 1); S.o.oppTemp = h.num("ot", 0); S.o.chains = (int)h.num("chains", 8); S.o.burn = (int)h.num("burn", 60); S.o.thin = (int)h.num("thin", 8);
  for (auto& e : c.hist) if (S.nh < MAXH) S.h[S.nh++] = e;
  { u64 later[4] = {0, 0, 0, 0}; for (int k = S.nh - 1; k >= 0; k--) { const int q = S.h[k].g.cur; later[q] |= S.h[k].m.set; S.h[k].later = later[q]; } }
  searchInit(S, seed);
  Combo C[MAXC]; float out[2 * MAXC]; int n = fastCands(g, 0, C); Combo ob;
  if (obviousC(g, 0, C, n, ob)) return ob;
  if (g.last.type != T_PASS) C[n++] = PASS();
  if (n == 1) return C[0];
  netPlays(S.N, g, 0, C, n, out);
  // the most promising plays by the network
  std::vector<int> ord(n); for (int i = 0; i < n; i++) ord[i] = i;
  std::stable_sort(ord.begin(), ord.end(), [&](int a, int b) { return out[2 * a] > out[2 * b]; });
  const int K = std::min(n, (int)h.num("cand", 8)); const double gap = h.num("gap", 1e9);
  std::vector<Combo> P; std::vector<double> Q; for (int i = 0; i < K; i++) if (!i || out[2 * ord[i]] > out[2 * ord[0]] - gap) { P.push_back(C[ord[i]]); Q.push_back(out[2 * ord[i]]); }
  const int m = (int)P.size(), mx = (int)h.num("deals", 200), mn = std::min(mx, (int)h.num("min", 100)), batch = (int)h.num("batch", 50); const double z = h.num("z", 2.5), prior = h.num("prior", 60);
  if (m == 1 || mx <= 0) return P[0];
  std::vector<std::vector<float>> V(m); std::vector<double> sum(m, 0); std::vector<char> alive(m, 1); int d = 0;
  while (d < mx) {
    for (int b = 0; b < batch && d < mx; b++, d++) {
      Game base; nextDeal(S, base);
      for (int i = 0; i < m; i++) if (alive[i]) { Game x = base; applyMove(x, P[i]); playOutNet(S, x); const double s = pointsFor(x, 0); sum[i] += s; V[i].push_back((float)s); }
    }
    if (d < mn) continue;
    // (values with the prior: the network's, moved by the same amount for every play to where the simulated ones are)
    double sh = 0; int na = 0; for (int i = 0; i < m; i++) if (alive[i]) { sh += sum[i] / d - Q[i]; na++; } sh /= na;
    auto val = [&](int i) { return (sum[i] + prior * (Q[i] + sh)) / (d + prior); };
    int b = -1; for (int i = 0; i < m; i++) if (alive[i] && (b < 0 || val(i) > val(b))) b = i;
    for (int i = 0; i < m; i++) if (alive[i] && i != b) {
      double s1 = 0, s2 = 0; for (int j = 0; j < d; j++) { const double x = V[b][j] - V[i][j]; s1 += x; s2 += x * x; }
      const double md = s1 / d, se = std::sqrt(std::max(1e-9, s2 / d - md * md) / d); if (val(b) - val(i) > z * se * d / (d + prior)) alive[i] = 0;
    }
    na = 0; for (int i = 0; i < m; i++) na += alive[i]; if (na == 1) break;
  }
  double sh = 0; int na = 0; for (int i = 0; i < m; i++) if (alive[i]) { sh += sum[i] / d - Q[i]; na++; } sh /= na;
  int b = -1; double bv = 0; for (int i = 0; i < m; i++) if (alive[i]) { const double v = (sum[i] + prior * (Q[i] + sh)) / (d + prior); if (b < 0 || v > bv) { b = i; bv = v; } }
  info.deals += d; info.dec++;
  return P[b];
}
static Combo heroMove(const Hero& h, const Game& g, Ctx& c, u32 seed, Info& info) {
  if (h.name == "smart") return playSmart(g, 0, c.L);
  if (h.name == "s") return playS(g, 0, c.L);
  if (h.name == "nn") { Search& S = *c.S; netBind(S.N, h.net.m.get(), h.net.w1, h.net.w2, h.net.w3); Rng r(1); return netMove(S.N, g, 0, S.w, r, 0); }
  if (h.name == "search") return searchPick(h, g, c, seed, info);
  // b37: the page's advice before the network (神幣優先, its settings; max: the most deals, 3000 there)
  genLegal(g, 0, c.L); List& L = c.L;
  if (!L.n) return PASS();
  int f = -1; for (int i = 0; i < L.n; i++) if (sizeOf(L.a[i]) == cnt(g, 0) && (f < 0 || winnerMult(L.a[i]) > winnerMult(L.a[f]))) f = i;
  if (f >= 0) return L.a[f];
  if (L.n == 1 && g.last.type == T_PASS) return L.a[0];
  PimcPol pol; pol.adapt = true; pol.mx = (int)h.num("max", 3000); pol.mn = std::min(300, pol.mx); pol.nest = (int)h.num("nest", 2); pol.passes = &c.passes; pol.passW = 0.3; pol.passMode = 2; pol.seed = seed;
  PimcOut r = choosePIMC(g, 0, L, pol); info.deals += r.deals; info.dec++;
  return preferKeep(g.hand[0], r.st, r.card, h.num("close", 2));
}
static void swapHands(u64* h, u32 seed, u64 mine, bool useMine) {
  Rng r(seed); u64 gave[4]; u8 pool[12]; int n = 0;
  for (int q = 0; q < 4; q++) { gave[q] = q == 0 && useMine ? mine : autoSwap(h[q]); for (u64 x = gave[q]; x; x &= x - 1) pool[n++] = (u8)lowBit(x); }
  for (int i = n - 1; i > 0; i--) { int j = r.below(i + 1); u8 t = pool[i]; pool[i] = pool[j]; pool[j] = t; }
  int k = 0; for (int q = 0; q < 4; q++) { const int c = pc64(gave[q]); h[q] &= ~gave[q]; for (int i = 0; i < c; i++) h[q] |= 1ull << pool[k++]; }
}
struct Res { double pts; int win; };
static Res playGame(u32 seed, int rot, const Hero& h, int kind, const Hero* oppNet, Ctx& c, Info& info, bool swap) {
  u64 h0[4], hd[4]; dealHands(seed, h0); for (int q = 0; q < 4; q++) hd[q] = h0[(q + rot) & 3];
  if (swap) swapHands(hd, seed ^ 0x5bd1e995u ^ rot, 0, false);
  int cur = 0; for (int q = 0; q < 4; q++) if (hd[q] & 1) cur = q;
  Game g; newGame(g, hd, cur, swap); Opp o[4]; for (int q = 1; q < 4; q++) o[q] = makeOpp(oppNet ? O_S : kind, q, (u64)seed * 4 + rot);
  c.passes.clear(); c.hist.clear(); Net ON; if (oppNet) netBind(ON, oppNet->net.m.get(), oppNet->net.w1, oppNet->net.w2, oppNet->net.w3); Rng nr(seed * 31 + rot);
  for (int k = 1; g.winner < 0 && k <= 400; k++) {
    const int p = g.cur; Combo m;
    if (!p) m = heroMove(h, g, c, (u32)((u64)seed * 131 + rot * 17 + k * 7), info);
    else {
      if (!oppNet) m = oppMove(g, p, o[p], c.L); else if (oppNet->name == "search") { Hero x; m = PASS(); } else m = netMove(ON, g, p, c.S->w, nr, oppNet->num("temp", 0));
      if (m.type == T_PASS && g.last.type != T_PASS) c.passes.push_back({p, g.last});
      Seen e; e.g = g; e.m = m; e.later = 0; c.hist.push_back(e);
    }
    applyMove(g, m);
  }
  return {pointsFor(g, 0), g.winner == 0};
}
int main(int argc, char** argv) {
  if (argc < 4) { fprintf(stderr, "match <deals> <opponents> <you> ...\n"); return 1; }
  const int deals = atoi(argv[1]); std::string opp = argv[2]; std::vector<Hero> H; for (int i = 3; i < argc; i++) H.push_back(parse(argv[i]));
  const u32 seed0 = getenv("SEED") ? (u32)atoll(getenv("SEED")) : 1; const int T = getenv("JOBS") ? atoi(getenv("JOBS")) : (int)std::thread::hardware_concurrency(); const bool swap = getenv("SWAP") && *getenv("SWAP") == '1';
  int kind = -1; for (int i = 0; i < O_N; i++) if (opp == ONAME[i]) kind = i;
  Hero on; const bool useNet = opp.rfind("nn:", 0) == 0; if (useNet) on = parse(opp.find('=') == std::string::npos ? "nn:net=" + opp.substr(3) : opp); else if (kind < 0) { fprintf(stderr, "opponents? %s\n", opp.c_str()); return 1; }
  const auto t0 = std::chrono::steady_clock::now();
  std::vector<std::vector<Res>> R(H.size(), std::vector<Res>(deals * 4)); std::vector<Info> I(H.size()); std::mutex mu; std::atomic<int> next{0};
  std::vector<std::thread> th;
  for (int t = 0; t < T; t++) th.emplace_back([&] {
    g_split = (SplitCache*)calloc(1, sizeof(SplitCache)); std::unique_ptr<Ctx> c(new Ctx); std::vector<Info> in(H.size());
    for (int d; (d = next++) < deals; ) { const u32 seed = (u32)(seed0 + (u64)d * 2654435761ull); for (int rot = 0; rot < 4; rot++) for (size_t i = 0; i < H.size(); i++) { const auto a = std::chrono::steady_clock::now(); R[i][d * 4 + rot] = playGame(seed, rot, H[i], kind, useNet ? &on : nullptr, *c, in[i], swap); in[i].ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a).count(); } }
    std::lock_guard<std::mutex> l(mu); for (size_t i = 0; i < H.size(); i++) { I[i].deals += in[i].deals; I[i].dec += in[i].dec; I[i].ms += in[i].ms; }
  });
  for (auto& t : th) t.join();
  printf("%d deals x 4 seats = %d games, opponents %s%s, %.0f s\n", deals, deals * 4, opp.c_str(), swap ? ", swap games" : "", std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
  auto stat = [&](const std::vector<double>& v, double& m, double& se) { m = 0; for (double x : v) m += x; m /= v.size(); double s = 0; for (double x : v) s += (x - m) * (x - m); se = std::sqrt(s / std::max<size_t>(1, v.size() - 1) / v.size()); };
  std::vector<double> base;
  for (size_t i = 0; i < H.size(); i++) {
    std::vector<double> v(deals), w(deals); int big = 0; for (int d = 0; d < deals; d++) { v[d] = w[d] = 0; for (int r = 0; r < 4; r++) { v[d] += R[i][d * 4 + r].pts / 4; w[d] += R[i][d * 4 + r].win / 4.0; if (R[i][d * 4 + r].pts <= -20) big++; } }
    double m, se, wm, wse; stat(v, m, se); stat(w, wm, wse);
    std::string nm = H[i].spec; if (nm.size() > 70) nm = nm.substr(0, 20) + ".." + nm.substr(nm.size() - 48);
    printf("%-60s %+7.2f ± %.2f  win %.1f%%  -20: %.1f%%", nm.c_str(), m, se, 100 * wm, 100.0 * big / (deals * 4));
    if (I[i].dec) printf("  deals %.0f, %.0f ms/decision", (double)I[i].deals / I[i].dec, I[i].ms / I[i].dec);
    if (!i) base = v; else { std::vector<double> x(deals); for (int d = 0; d < deals; d++) x[d] = v[d] - base[d]; double dm, ds; stat(x, dm, ds); printf("   vs first %+.2f ± %.2f", dm, ds); }
    printf("\n");
  }
}
