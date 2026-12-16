const parts = [];
const pad = (n) => String(n).padStart(2, "0");
for (let i = 0; i < 800000; i++) {
  const d = new Date(1700000000 * 1000);
  parts.push(`${d.getUTCFullYear()}-${pad(d.getUTCMonth() + 1)}-${pad(d.getUTCDate())} ${pad(d.getUTCHours())}:${pad(d.getUTCMinutes())}:${pad(d.getUTCSeconds())}`);
}
let t = 0;
for (const p of parts) t += p.length;
console.log(`t=${t}`);
