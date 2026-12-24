// The same games as native/parity.cpp, played by engine.js (see native/parity.sh).
"use strict";
const B = require("../engine.js"), M = require("../models.js"), MT = require("../test/match.js");
const [deals, opp, you, seed0, mx] = [+process.argv[2], process.argv[3], process.argv[4], +process.argv[5], +(process.argv[6] || 400)];
const hex = (s) => { let x = 0n; for (let r = 0; r < 13; r++) x |= BigInt(s[r]) << BigInt(4 * r); return x.toString(16); };
const out = [];
for (let d = 0; d < deals; d++) {
  const seed = (seed0 + d * 2654435761) >>> 0;
  for (let rot = 0; rot < 4; rot++) {
    const h0 = MT.dealHands(seed), hands = [0, 1, 2, 3].map((q) => h0[(q + rot) & 3]);
    const pols = [null, 1, 2, 3].map((q) => (q ? (opp === "rule" ? "rule" : MT.oppPolicy(opp, q, seed * 4 + rot)) : null));
    const g = B.newGame(hands, hands.findIndex((h) => B.has(h, 0)));
    const passes = [];
    let line = `${seed} ${rot}:`;
    for (let k = 1; g.winner < 0 && k <= 400; k++) {
      const p = g.cur; let m;
      if (p && pols[p] === "rule") { const L = B.genLegal(g, p); const f = L.find((c) => B.count(c.set) === B.count(g.hand[p])); m = !L.length ? B.PASS() : f || (L.length === 1 && g.last.type === B.T_PASS ? L[0] : B.ruleChoice(g, p, L).card); }
      else if (p) m = MT.oppMove(g, p, pols[p]);
      else if (you === "smart") m = B.choose(g, 0, { type: B.P_SMART });
      else if (you === "s") m = B.choose(g, 0, { type: B.P_S, w: M.W });
      else {
        const L = B.genLegal(g, 0), outs = L.filter((c) => B.isEmpty(B.minus(g.hand[0], c.set)));
        if (!L.length) m = B.PASS();
        else if (outs.length) m = outs.reduce((a, b) => (B.winnerMult(b) > B.winnerMult(a) ? b : a));
        else if (L.length === 1 && g.last.type === B.T_PASS) m = L[0];
        else {
          const pol = { type: B.P_PIMC, adapt: { z: 2.5, min: Math.min(300, mx), max: mx, batch: 100, budget: 1e9 }, maxCand: 8, rollType: B.P_S, w: M.W, seed: (seed * 131 + rot * 17 + k * 7) >>> 0, ev: true, winBonus: 0, nest: { depth: 2, deals: 12, cand: 4 }, passes, passW: 0.3, passMode: 2 };
          const r = B.choosePIMC(g, 0, L, pol);
          m = B.preferKeep(g.hand[0], r.stats, r.card, 2);
        }
      }
      if (p && m.type === B.T_PASS && g.last.type !== B.T_PASS) passes.push({ q: p, last: g.last });
      line += ` ${p}/${m.type}/${m.key}/${hex(m.set)}`;
      B.applyMove(g, m);
    }
    out.push(line + ` = ${B.pointsFor(g, 0).toFixed(4)}`);
  }
}
console.log(out.join("\n"));
