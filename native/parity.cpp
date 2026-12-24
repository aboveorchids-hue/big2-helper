// Prints every play of a set of games, to compare with the same games in JavaScript (native/parity.js):
//   parity <deals> <opponents> <you: smart|s|b37> <first seed>
#define B2_TLS thread_local
#include "players.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>

int main(int argc, char** argv) {
  const int deals = atoi(argv[1]); const char* opp = argv[2]; const char* you = argv[3]; const u32 seed0 = (u32)atoll(argv[4]);
  const int mx = argc > 5 ? atoi(argv[5]) : 400;
  int kind = -1; for (int i = 0; i < O_N; i++) if (!strcmp(ONAME[i], opp)) kind = i;
  g_split = (SplitCache*)calloc(1, sizeof(SplitCache));
  List* L = new List;
  for (int d = 0; d < deals; d++) {
    const u32 seed = (u32)(seed0 + (u64)d * 2654435761ull);
    for (int rot = 0; rot < 4; rot++) {
      u64 h0[4], h[4]; dealHands(seed, h0); for (int q = 0; q < 4; q++) h[q] = h0[(q + rot) & 3];
      int cur = 0; for (int q = 0; q < 4; q++) if (h[q] & 1) cur = q;
      Game g; newGame(g, h, cur);
      Opp o[4]; for (int q = 1; q < 4; q++) o[q] = makeOpp(kind, q, (u64)seed * 4 + rot);
      std::vector<PassRec> passes;
      printf("%u %d:", seed, rot);
      for (int k = 1; g.winner < 0 && k <= 400; k++) {
        const int p = g.cur; Combo m;
        if (p) m = oppMove(g, p, o[p], *L);
        else if (!strcmp(you, "smart")) m = playSmart(g, 0, *L);
        else if (!strcmp(you, "s")) m = playS(g, 0, *L);
        else {
          genLegal(g, 0, *L);
          bool done = false;
          if (!L->n) { m = PASS(); done = true; }
          for (int i = 0; i < L->n; i++) if (sizeOf(L->a[i]) == cnt(g, 0)) { if (!done || winnerMult(L->a[i]) > winnerMult(m)) m = L->a[i]; done = true; }
          if (!done && L->n == 1 && g.last.type == T_PASS) { m = L->a[0]; done = true; }
          if (!done) {
            PimcPol pol; pol.adapt = true; pol.mn = 300; pol.mx = mx; pol.nest = 2; pol.passes = &passes; pol.passW = 0.3; pol.passMode = 2;
            pol.seed = (u32)((u64)seed * 131 + rot * 17 + k * 7);
            if (pol.mn > pol.mx) pol.mn = pol.mx;
            PimcOut r = choosePIMC(g, 0, *L, pol); m = preferKeep(g.hand[0], r.st, r.card, 2);
          }
        }
        if (p && m.type == T_PASS && g.last.type != T_PASS) passes.push_back({p, g.last});
        printf(" %d/%d/%d/%llx", p, m.type, m.key, (unsigned long long)m.set);
        applyMove(g, m);
      }
      printf(" = %.4f\n", pointsFor(g, 0));
    }
  }
}
