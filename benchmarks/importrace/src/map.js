const keys = [];
for (let i = 0; i < 300000; i++) keys.push(`key${i}`);
const m = new Map();
for (let i = 0; i < 300000; i++) m.set(keys[i], i);
let s = 0;
for (const k of keys) s += m.get(k) ?? -1;
console.log(`s=${s}`);
