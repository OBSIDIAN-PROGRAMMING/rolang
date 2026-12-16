const argv = process.argv.slice(2);
let target = "", env = "staging", force = false;
if (argv.length > 1 && argv[0] === "push") target = argv[1];
for (let i = 2; i < argv.length; i++) {
  if (argv[i] === "--force") force = true;
  else if (argv[i] === "--env" && i + 1 < argv.length) env = argv[++i];
  else if (argv[i].startsWith("--env=")) env = argv[i].slice(6);
}
console.log(`${target} ${env} ${force}`);
