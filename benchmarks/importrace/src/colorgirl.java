public class colorgirl {
    public static void main(String[] args) {
        String red = "\u001b[31m", blue = "\u001b[44m", reset = "\u001b[0m", yellow = "\u001b[93m";
        String[] parts = new String[200000];
        for (int i = 0; i < 200000; i++)
            parts[i] = red + "red " + blue + " on blue" + reset + " and bright " + yellow;
        long t = 0;
        for (String p : parts) t += p.length();
        System.out.printf("t=%d%n", t);
    }
}
