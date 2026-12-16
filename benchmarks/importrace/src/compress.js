const zlib = require("zlib");
const msg = Buffer.from("hello hello hello, compressible world! ".repeat(200));
let ok = 0, t = 0;
for (let i = 0; i < 8000; i++) {
  const packed = zlib.deflateSync(msg).toString("base64");
  const back = zlib.inflateSync(Buffer.from(packed, "base64"));
  t += back.length;
  if (back.equals(msg)) ok++;
}
console.log(`ok=${ok} t=${t}`);
