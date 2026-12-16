public class regex {
    public static void main(String[] args) {
        String text = "abc123def456ghi789jkl012".repeat(150);
        java.util.regex.Pattern pat = java.util.regex.Pattern.compile("[0-9]+");
        long total = 0, lens = 0;
        for (int i = 0; i < 3000; i++) {
            java.util.regex.Matcher m = pat.matcher(text);
            while (m.find()) { total++; lens += m.end() - m.start(); }
        }
        System.out.printf("total=%d lens=%d%n", total, lens);
    }
}
