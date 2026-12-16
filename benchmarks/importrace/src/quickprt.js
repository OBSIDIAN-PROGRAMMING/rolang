const parts = [];
for (let i = 0; i < 300000; i++)
  parts.push(`${String(i).padStart(8, "0")}|${i.toString(16)}|${(i * 0.5).toFixed(2)}|${i}`);
let t = 0;
for (const p of parts) t += p.length;
console.log(`t=${t}`);
