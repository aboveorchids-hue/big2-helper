// How good is a swap? For hands with two ways (or more) of swapping: whole games after each of them, on the same tables, you
// played by the network and the others by each kind of player (match.cpp's names, or nn:<net>).
//   swaps <list> <tables a hand> net=<net> <opponents> ...
// list: a line for each hand: the 13 cards, then what each way gives away (sets in hex); from test/swaps.js. The others'
// hands at random, most of them giving their loose low cards (othersSwap).
#define main match_main
#include "match.cpp"
#undef main

int main(int argc, char** argv) {
  if (argc < 5) { fprintf(stderr, "swaps <list> <tables> net=<net> <opponents> ...\n"); return 1; }
  std::vector<std::vector<u64>> L; { FILE* f = fopen(argv[1], "r"); char b[400]; while (f && fgets(b, 400, f)) { std::vector<u64> v; char* p = b; for (;;) { char* e; const u64 x = strtoull(p, &e, 16); if (e == p) break; v.push_back(x); p = e; } if (v.size() > 2) L.push_back(v); } if (f) fclose(f); }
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
    for (int w = 0; w < W; w++) { double m = 0, d = 0, d2 = 0; for (auto& r : R) { m += r[w] / L.size(); const double x = r[w] - r[0]; d += x; d2 += x * x; } d /= L.size(); printf("  %+.2f", m); if (w) printf(" (%+.2f ± %.2f)", d, std::sqrt((d2 / L.size() - d * d) / L.size())); }
    printf("\n"); fflush(stdout);
  }
}
