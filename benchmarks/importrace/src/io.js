const fs = require("fs");
let s = 0;
for (const line of fs.readFileSync(process.argv[2], "utf8").split("\n")) {
  const t = line.trim();
  if (t) s += parseInt(t, 10);
}
console.log(`s=${s}`);
