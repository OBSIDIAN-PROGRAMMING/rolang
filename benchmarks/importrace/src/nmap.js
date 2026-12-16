const { execFileSync } = require("child_process");
let out = "";
try {
  out = execFileSync("nmap", ["-p", "22,80,443", "--open", "-T4", "127.0.0.1"], { encoding: "utf8" });
} catch (e) { out = String(e.stdout || ""); }
const b = (x) => x ? "true" : "false";
console.log(`p22=${b(out.includes("22/tcp"))} p80=${b(out.includes("80/tcp"))} p443=${b(out.includes("443/tcp"))} len=${b(out.length > 0)}`);
