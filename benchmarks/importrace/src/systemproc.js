const path = require("path");
let t = 0;
for (let i = 0; i < 600000; i++) {
  const joined = path.join("/tmp/a/b", `file${i}.txt`);
  t += joined.length + path.dirname(joined).length + path.basename(joined).length;
}
console.log(`t=${t}`);
