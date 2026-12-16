const fs = require("fs");
const path = require("path");
const d = process.argv[2];
const names = fs.readdirSync(d).filter((n) => !n.startsWith("."));
let t = 0;
for (let rep = 0; rep < 8; rep++)
  for (const n of names) t += fs.readFileSync(path.join(d, n)).length;
console.log(`t=${t} n=${names.length}`);
