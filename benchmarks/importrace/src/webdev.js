const HEAD = '<!DOCTYPE html>\n<html>\n<head>\n<meta charset="utf-8">\n<style>\n';
const CSS = '#title { color: #e07a2f; }\n#btn { background: #2f7de0; color: #fff; }\n';
const MID1 = '</style>\n</head>\n<body>\n';
const HTML = '<h1 id="title">Hello from RoLang</h1>\n<button id="btn">Click me</button>\n<p id="msg">not clicked yet</p>\n';
const MID2 = '</script>\n</body>\n</html>\n';
const JS = 'document.getElementById("btn").addEventListener("click", () => {\n    document.getElementById("msg").textContent = "clicked!";\n});\n';
let t = 0;
for (let i = 0; i < 100000; i++) {
  const pg = HEAD + CSS + MID1 + HTML + "<script>\n" + JS + MID2;
  t += pg.length;
}
console.log(`t=${t}`);
