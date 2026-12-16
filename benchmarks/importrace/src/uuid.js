const crypto = require("crypto");
let t = 0, v = 0;
for (let i = 0; i < 1000000; i++) {
  const u = crypto.randomUUID();
  if (u[14] === "4") t++;
  const c = u[19];
  if (c === "8" || c === "9" || c === "a" || c === "b") v++;
  t += u.length;
}
console.log(`t=${t} v=${v}`);
