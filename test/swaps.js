// The swap advice of today (the AI) and of b37 (hand-written players) on the same hands, written out for native/swaps.cpp to
// play after each of them: one line a hand, the 13 cards, then what no swap, b37 and the AI give away (sets in hex).
// Run: node test/swaps.js <hands> <file> [seconds a hand for the AI, on one thread] [folder with big2.wasm and net.bin]
// (env SEED: first hand; JOBS: processes)
"use strict";
const fs = require("fs"), os = require("os"), { fork } = require("child_process"), B = require("../engine.js"), M = require("../models.js"), SW = require("../swap.js"), MT = require("./match.js");
const HANDS = +process.argv[2], FILE = process.argv[3], SEC = +(process.argv[4] || 8), DIR = process.argv[5] || null;
const hex = (ids) => { let x = 0n; for (const c of ids) x |= 1n << BigInt(c); return x.toString(16); };
if (process.env.PART) (async () => {
  const pool = await require("./nnpool.js").make(DIR, 1), [a, n] = process.env.PART.split("/").map(Number), out = [];
  for (let i = a; i < HANDS; i += n) {
    const my = B.toIds(MT.dealHands((+process.env.SEED || 7001) + i)[0]), t0 = Date.now();
    const old = SW.advise(my, { adapt: { z: 2.5, min: 300, max: 8000, batch: 100 }, budget: 60000, W: M.W }), t1 = Date.now();
    const ai = await pool.runSwapNN(my, { adapt: { z: 2.5, min: 300, max: 20000 }, budget: SEC * 1000 });
    out.push([i, [my, [], old.best.gave, ai.best.gave].map(hex).join(" "), t1 - t0, old.best.n, Date.now() - t1, ai.best.n]);
  }
  process.send(out);
})();
else (async () => {
  const n = +process.env.JOBS || os.cpus().length;
  const all = (await Promise.all(Array.from({ length: n }, (_, i) => new Promise((ok) => fork(__filename, process.argv.slice(2), { env: Object.assign({}, process.env, { PART: `${i}/${n}` }) }).on("message", ok))))).flat().sort((a, b) => a[0] - b[0]);
  fs.writeFileSync(FILE, all.map((x) => x[1]).join("\n") + "\n");
  const avg = (k) => (all.reduce((s, x) => s + x[k], 0) / all.length).toFixed(0), same = all.filter((x) => { const w = x[1].split(" "); return w[2] === w[3]; }).length;
  console.log(`${all.length} hands, the same swap ${Math.round(100 * same / all.length)}%; b37 ${avg(2)} ms, ${avg(3)} tables; AI ${avg(4)} ms, ${avg(5)} tables`);
  process.exit(0);
})();
