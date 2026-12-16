const http = require("http");
const agent = new http.Agent({ keepAlive: true });
const url = `http://127.0.0.1:${process.argv[2]}/`;
function getOnce() {
  return new Promise((resolve, reject) => {
    http.get(url, { agent }, (res) => {
      let n = 0;
      res.on("data", (c) => { n += c.length; });
      res.on("end", () => resolve(n));
    }).on("error", reject);
  });
}
(async () => {
  let t = 0;
  for (let i = 0; i < 6000; i++) t += await getOnce();
  console.log(`t=${t}`);
})();
