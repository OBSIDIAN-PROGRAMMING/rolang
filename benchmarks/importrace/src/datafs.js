const fs = require("fs");
const lines = fs.readFileSync("/tmp/importrace_data.csv", "utf8").split("\n");
let tot = 0, usum = 0, rows = 0;
for (let i = 1; i < lines.length; i++) {
  const p = lines[i].split(",");
  if (p.length < 3) continue;
  usum += parseInt(p[1], 10); tot += parseInt(p[2], 10); rows++;
}
const avg = rows > 0 ? usum / rows : 0;
console.log(`rows=${rows} total=${tot} avg2=${avg.toFixed(2)}`);
