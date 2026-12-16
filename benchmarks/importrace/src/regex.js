const text = "abc123def456ghi789jkl012".repeat(150);
let total = 0, lens = 0;
for (let i = 0; i < 3000; i++) {
  const found = text.match(/[0-9]+/g) || [];
  total += found.length;
  for (const f of found) lens += f.length;
}
console.log(`total=${total} lens=${lens}`);
