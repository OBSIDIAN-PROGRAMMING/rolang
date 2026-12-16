const arr = [];
for (let i = 0; i < 200; i++) arr.push((i * 7) % 1000);
const parts = [];
for (let i = 0; i < 30000; i++) parts.push(JSON.stringify(arr));
let t = 0;
for (const p of parts) t += p.length;
const data = JSON.parse(parts[123]);
console.log(`t=${t} v=${data[3]}`);
