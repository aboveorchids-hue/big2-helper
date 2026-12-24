// Does the AI find out what kind of player sits where? A few hands against a player of each kind (the hand-written ones of
// test/match.js), each hand learned from when it is over as the page does (pool.js learn); prints what it takes them for.
// Run: node test/habits.js [hands]
"use strict";
const B = require("../engine.js"), M = require("../models.js"), MT = require("./match.js"), HANDS = +(process.argv[2] || 6), KINDS = ["規則型", "權重型", "先出多張型", "新手型", "代打", "留大牌型", "搶牌權型", "自成一格"];
(async () => {
  const pool = await require("./nnpool.js").make(null, 2);
  const text = (m) => [1, 2, 3].map((q) => { const n = {}; for (const r of m[q]) { const k = r[0] ? KINDS[r[1]] : "AI 型"; n[k] = (n[k] || 0) + 1; } return `${q}: ${Object.entries(n).sort((a, b) => b[1] - a[1]).slice(0, 3).map(([k, c]) => k + " " + Math.round(100 * c / m[q].length) + "%").join(" ")}`; }).join("  |  ");
  for (const who of [["smart", "s", "greedy"], ["greedy", "smart", "s"]]) {
    pool.remember(null); console.log("really:", who.join(", "));
    for (let d = 0; d < HANDS; d++) {
      const hands = MT.dealHands(100 + d), g = B.newGame(hands, hands.findIndex((h) => B.has(h, 0))), pols = [null, ...who.map((k, i) => MT.oppPolicy(k, i + 1, 5))], events = [];
      for (let k = 0; g.winner < 0 && k < 400; k++) { const p = g.cur, m = p ? MT.oppMove(g, p, pols[p]) : B.choose(g, 0, { type: 4, w: M.W }); events.push({ s: p, c: B.toIds(m.set), n: B.count(m.set) }); B.applyMove(g, m); }
      const m = await pool.learn({ my: B.toIds(g.hand[0]), counts: g.hand.map(B.count), swap: false, last: null, lastP: -1, passed: [], first: false, played: B.toIds(g.played), events }, 77 + d);
      if (d % 2) console.log(`  after ${d + 1} hands ${text(m)}`);
    }
  }
})();
