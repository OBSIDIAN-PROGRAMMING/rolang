const crypto = require("crypto");
const key = crypto.pbkdf2Sync("race-passphrase-1", "RoLang ninja_crypt v1", 100000, 32, "sha256");
const msg = Buffer.from("0123456789abcdef".repeat(64));
let t = 0;
for (let i = 0; i < 3000; i++) {
  const nonce = crypto.randomBytes(12);
  const enc = crypto.createCipheriv("chacha20-poly1305", key, nonce);
  const ct = Buffer.concat([enc.update(msg), enc.final(), enc.getAuthTag()]);
  const dec = crypto.createDecipheriv("chacha20-poly1305", key, nonce);
  dec.setAuthTag(ct.subarray(ct.length - 16));
  const pt = Buffer.concat([dec.update(ct.subarray(0, ct.length - 16)), dec.final()]);
  t += pt.length;
  if (pt.equals(msg)) t++;
}
console.log(`t=${t}`);
