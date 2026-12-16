const crypto = require("crypto");
const chunk = Buffer.from("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");
let t = 0;
for (let i = 0; i < 6000; i++) {
  const h = crypto.createHash("sha256");
  for (let j = 0; j < 200; j++) h.update(chunk);
  const hx = h.digest("hex");
  t += hx.length + hx.charCodeAt(0);
}
console.log(`t=${t}`);
