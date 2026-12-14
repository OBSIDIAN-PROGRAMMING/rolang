fn main(){
    let head = "<!DOCTYPE html>\n<html>\n<head>\n<meta charset=\"utf-8\">\n<style>\n";
    let css = "#title { color: #e07a2f; }\n#btn { background: #2f7de0; color: #fff; }\n";
    let mid1 = "</style>\n</head>\n<body>\n";
    let html = "<h1 id=\"title\">Hello from RoLang</h1>\n<button id=\"btn\">Click me</button>\n<p id=\"msg\">not clicked yet</p>\n";
    let mid2 = "</script>\n</body>\n</html>\n";
    let js = "document.getElementById(\"btn\").addEventListener(\"click\", () => {\n    document.getElementById(\"msg\").textContent = \"clicked!\";\n});\n";
    let mut pages: Vec<String> = Vec::with_capacity(100000);
    for _ in 0..100000 {
        pages.push(format!("{}{}{}{}<script>\n{}{}", head, css, mid1, html, js, mid2));
    }
    let mut t: i64 = 0;
    for p in &pages { t += p.len() as i64; }
    println!("t={}", t);
}
