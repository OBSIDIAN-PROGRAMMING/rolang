const red = "\x1b[31m", blue = "\x1b[44m", reset = "\x1b[0m", yellow = "\x1b[93m";
const parts = [];
for (let i = 0; i < 200000; i++)
  parts.push(`${red}red ${blue} on blue${reset} and bright ${yellow}`);
let t = 0;
for (const p of parts) t += p.length;
console.log(`t=${t}`);
