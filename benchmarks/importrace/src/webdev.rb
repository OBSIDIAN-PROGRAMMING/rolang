HEAD = "<!DOCTYPE html>\n<html>\n<head>\n<meta charset=\"utf-8\">\n<style>\n"
CSS = "#title { color: #e07a2f; }\n#btn { background: #2f7de0; color: #fff; }\n"
MID1 = "</style>\n</head>\n<body>\n"
HTML = "<h1 id=\"title\">Hello from RoLang</h1>\n<button id=\"btn\">Click me</button>\n<p id=\"msg\">not clicked yet</p>\n"
MID2 = "</script>\n</body>\n</html>\n"
JS = "document.getElementById(\"btn\").addEventListener(\"click\", () => {\n    document.getElementById(\"msg\").textContent = \"clicked!\";\n});\n"
pages = Array.new(100000) { HEAD + CSS + MID1 + HTML + "<script>\n" + JS + MID2 }
t = pages.sum(&:length)
puts "t=#{t}"
