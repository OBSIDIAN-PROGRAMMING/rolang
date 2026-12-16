public class webdev {
    static final String HEAD = "<!DOCTYPE html>\n<html>\n<head>\n<meta charset=\"utf-8\">\n<style>\n";
    static final String CSS = "#title { color: #e07a2f; }\n#btn { background: #2f7de0; color: #fff; }\n";
    static final String MID1 = "</style>\n</head>\n<body>\n";
    static final String HTML = "<h1 id=\"title\">Hello from RoLang</h1>\n<button id=\"btn\">Click me</button>\n<p id=\"msg\">not clicked yet</p>\n";
    static final String MID2 = "</script>\n</body>\n</html>\n";
    static final String JS = "document.getElementById(\"btn\").addEventListener(\"click\", () => {\n    document.getElementById(\"msg\").textContent = \"clicked!\";\n});\n";
    public static void main(String[] args) {
        String page = HEAD + CSS + MID1 + HTML + "<script>\n" + JS + MID2;
        long t = 0;
        for (int i = 0; i < 100000; i++) {
            String pg = HEAD + CSS + MID1 + HTML + "<script>\n" + JS + MID2;
            t += pg.length();
        }
        System.out.printf("t=%d%n", t);
    }
}
