// How good is a swap? For hands with two ways (or more) of swapping: whole games after each of them, on the same tables, you
// played by the network and the others by each kind of player (match.cpp's names, or nn:<net>).
//   swaps <list> <tables a hand> net=<net> <opponents> ...
// prints the average of each way, (what it gains over the first), [over the second]
// list: a line for each hand: the 13 cards, then what each way gives away (sets in hex); from test/swaps.js. The others'
// hands at random, most of them giving their loose low cards (othersSwap).
#define main match_main
#include "match.cpp"
#undef main
#include <ctime>

// ---- ways of choosing a swap ----
// stages: so many more tables for every way still in, how many stay in after it, and how far each game is played: 0 to its
// end, n to your n-th choice, worth what the network says then. e.g. 32:60:1/200:12:1/400:1:0
struct Stage { int tables, keep, stop; };
static u64 pickSwap(Search& S, u64 mine, const std::vector<Stage>& stages, u32 seed, double prior) {
  std::vector<u64> way; { std::vector<u64> c; for (u64 x = mine; x; x &= x - 1) c.push_back(x & -x); way.push_back(0); for (int i = 0; i < 13; i++) { way.push_back(c[i]); for (int j = i + 1; j < 13; j++) { way.push_back(c[i] | c[j]); for (int k = j + 1; k < 13; k++) way.push_back(c[i] | c[j] | c[k]); } } }
  std::vector<int> in; for (size_t i = 0; i < way.size(); i++) in.push_back((int)i);
  std::vector<double> sum(way.size(), 0), last(way.size(), 0); double n = 0; int stop = stages[0].stop; Rng& r = S.r; searchInit(S, seed); S.nh = 0;
  for (const Stage& st : stages) {
    if (st.stop != stop) { double a = 0; for (int i : in) a += sum[i] / n / in.size(); for (int i : in) { last[i] = sum[i] / n - a; sum[i] = 0; } n = 0; stop = st.stop; }
    S.o.stop = st.stop;
    for (int d = 0; d < st.tables; d++) {
      u8 k[39]; int m = 0; for (u64 x = ALL52 & ~mine; x; x &= x - 1) k[m++] = (u8)lowBit(x);
      for (int i = 38; i > 0; i--) std::swap(k[i], k[r.below(i + 1)]);
      u64 h[4] = {mine, 0, 0, 0}, gave[4]; for (int i = 0; i < 39; i++) h[1 + i / 13] |= 1ull << k[i]; for (int q = 1; q < 4; q++) gave[q] = othersSwap(h[q], r);
      const u32 mix = r.next(); S.cc = 0; for (int q = 1; q < 4; q++) S.who[0][q] = (i8)drawType(S, q, S.hab[0][q], S.rec[0][q]);
      for (int i : in) { u64 x[4] = {h[0], h[1], h[2], h[3]}; gave[0] = way[i]; Rng z(mix); swapCards(x, gave, z); int cur = 0; for (int q = 0; q < 4; q++) if (x[q] & 1) cur = q; Game g; newGame(g, x, cur, 1); sum[i] += playOutNet(S, g); }
    }
    n += st.tables; auto val = [&](int i) { return (sum[i] + prior * last[i]) / (n + prior); };
    std::sort(in.begin(), in.end(), [&](int a, int b) { return val(a) > val(b); }); if ((int)in.size() > st.keep) in.resize(st.keep);
  }
  return way[in[0]];
}
static std::vector<Stage> stagesOf(const std::string& s) { std::vector<Stage> v; const char* p = s.c_str(); while (*p) { Stage x; int k = 0; if (sscanf(p, "%d:%d:%d%n", &x.tables, &x.keep, &x.stop, &k) != 3) break; v.push_back(x); p += k; if (*p == '/') p++; } return v; }
// swaps pick <list> <list out> net=<net> <stages> ...: the list with what each way of choosing gives away added to each line
static int pickAll(int argc, char** argv) {
  std::vector<std::vector<u64>> L; { FILE* f = fopen(argv[2], "r"); char b[600]; while (f && fgets(b, 600, f)) { std::vector<u64> v; char* p = b; for (;;) { char* e; const u64 x = strtoull(p, &e, 16); if (e == p) break; v.push_back(x); p = e; } if (!v.empty()) L.push_back(v); } if (f) fclose(f); }
  const int T = getenv("JOBS") ? atoi(getenv("JOBS")) : (int)std::thread::hardware_concurrency(); const Hero me = parse("nn:" + std::string(argv[4])); const int W = argc - 5; std::vector<double> ms(W, 0); std::vector<std::vector<u64>> R(L.size(), std::vector<u64>(W)); std::atomic<int> next{0}; std::vector<std::thread> th; std::mutex mu;
  for (int t = 0; t < T; t++) th.emplace_back([&] {
    g_split = (SplitCache*)calloc(1, sizeof(SplitCache)); std::unique_ptr<Ctx> c(new Ctx); Search& S = *c->S; netBind(S.N, me.net.m.get(), me.net.nin, me.net.w1, me.net.w2, me.net.w3); S.me = 0; S.o = SearchOpt(); S.o.habit = 0.5; S.o.fit = 0.2;
    for (int i; (i = next++) < (int)L.size(); ) for (int w = 0; w < W; w++) { timespec a, b; clock_gettime(CLOCK_THREAD_CPUTIME_ID, &a); R[i][w] = pickSwap(S, L[i][0], stagesOf(argv[5 + w]), 77 + i, 100); clock_gettime(CLOCK_THREAD_CPUTIME_ID, &b); std::lock_guard<std::mutex> l(mu); ms[w] += (b.tv_sec - a.tv_sec) * 1e3 + (b.tv_nsec - a.tv_nsec) / 1e6; }
  });
  for (auto& t : th) t.join();
  FILE* f = fopen(argv[3], "w"); for (size_t i = 0; i < L.size(); i++) { for (size_t j = 0; j < L[i].size(); j++) fprintf(f, "%s%llx", j ? " " : "", (unsigned long long)L[i][j]); for (u64 x : R[i]) fprintf(f, " %llx", (unsigned long long)x); fprintf(f, "\n"); } fclose(f);
  for (int w = 0; w < W; w++) printf("%-30s %.0f ms a hand (one thread)\n", argv[5 + w], ms[w] / L.size()); return 0;
}

int main(int argc, char** argv) {
  if (argc > 5 && !strcmp(argv[1], "pick")) return pickAll(argc, argv);
  if (argc < 5) { fprintf(stderr, "swaps <list> <tables> net=<net> <opponents> ...\n"); return 1; }
  std::vector<std::vector<u64>> L; { FILE* f = fopen(argv[1], "r"); char b[600]; while (f && fgets(b, 600, f)) { std::vector<u64> v; char* p = b; for (;;) { char* e; const u64 x = strtoull(p, &e, 16); if (e == p) break; v.push_back(x); p = e; } if (v.size() > 2) L.push_back(v); } if (f) fclose(f); }
  if (L.empty()) { fprintf(stderr, "no hands\n"); return 1; }
  const int tables = atoi(argv[2]), T = getenv("JOBS") ? atoi(getenv("JOBS")) : (int)std::thread::hardware_concurrency(), W = (int)L[0].size() - 1; const Hero me = parse("nn:" + std::string(argv[3]));
  for (int a = 4; a < argc; a++) {
    const std::string opp = argv[a]; int kind = -1; for (int i = 0; i < O_N; i++) if (opp == ONAME[i]) kind = i;
    Hero on; const bool useNet = opp.rfind("nn:", 0) == 0; if (useNet) on = parse("nn:net=" + opp.substr(3)); else if (kind < 0) { fprintf(stderr, "opponents? %s\n", opp.c_str()); return 1; }
    std::vector<std::vector<double>> R(L.size(), std::vector<double>(W, 0)); std::atomic<int> next{0}; std::vector<std::thread> th;
    for (int t = 0; t < T; t++) th.emplace_back([&] {
      g_split = (SplitCache*)calloc(1, sizeof(SplitCache)); std::unique_ptr<Ctx> c(new Ctx); Net M, ON; netBind(M, me.net.m.get(), me.net.nin, me.net.w1, me.net.w2, me.net.w3); if (useNet) netBind(ON, on.net.m.get(), on.net.nin, on.net.w1, on.net.w2, on.net.w3);
      for (int i; (i = next++) < (int)L.size(); ) for (int d = 0; d < tables; d++) {
        Rng r(1000003u * (i + 1) + d); u8 k[39]; int n = 0; for (u64 x = ALL52 & ~L[i][0]; x; x &= x - 1) k[n++] = (u8)lowBit(x);
        for (int j = 38; j > 0; j--) std::swap(k[j], k[r.below(j + 1)]);
        u64 h[4] = {L[i][0], 0, 0, 0}, gave[4]; for (int j = 0; j < 39; j++) h[1 + j / 13] |= 1ull << k[j]; for (int q = 1; q < 4; q++) gave[q] = othersSwap(h[q], r);
        const u32 mix = r.next();
        for (int w = 0; w < W; w++) {
          u64 x[4] = {h[0], h[1], h[2], h[3]}; gave[0] = L[i][1 + w]; Rng m(mix); swapCards(x, gave, m);
          int cur = 0; for (int q = 0; q < 4; q++) if (x[q] & 1) cur = q;
          Game g; newGame(g, x, cur, 1); Opp o[4]; for (int q = 1; q < 4; q++) o[q] = makeOpp(useNet ? O_S : kind, q, mix); Rng z(mix);
          for (int s = 0; s < 400 && g.winner < 0; s++) { const int p = g.cur; applyMove(g, !p ? bestSuits(M, g, 0, netMove(M, g, 0, c->S->w, z, 0)) : useNet ? netMove(ON, g, p, c->S->w, z, 0) : oppMove(g, p, o[p], c->L)); }
          R[i][w] += (double)pointsFor(g, 0) / tables;
        }
      }
    });
    for (auto& t : th) t.join();
    printf("%-10s %d hands x %d tables:", opp.substr(0, 10).c_str(), (int)L.size(), tables);
    for (int w = 0; w < W; w++) { double m = 0, d = 0, d2 = 0; for (auto& r : R) { m += r[w] / L.size(); const double x = r[w] - r[0]; d += x; d2 += x * x; } d /= L.size(); printf("  %+.2f", m); if (w) printf(" (%+.2f ± %.2f)", d, std::sqrt((d2 / L.size() - d * d) / L.size()));
      if (w > 1) { d = d2 = 0; for (auto& r : R) { const double x = r[w] - r[1]; d += x; d2 += x * x; } d /= L.size(); printf(" [%+.2f ± %.2f]", d, std::sqrt((d2 / L.size() - d * d) / L.size())); } }
    printf("\n"); fflush(stdout);
  }
}
