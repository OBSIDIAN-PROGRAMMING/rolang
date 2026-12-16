public class json {
    public static void main(String[] args) {
        int[] arr = new int[200];
        for (int i = 0; i < 200; i++) arr[i] = (i * 7) % 1000;
        String[] parts = new String[30000];
        long t = 0;
        for (int r = 0; r < 30000; r++) {
            StringBuilder sb = new StringBuilder("[");
            for (int i = 0; i < arr.length; i++) { if (i > 0) sb.append(','); sb.append(arr[i]); }
            sb.append(']');
            parts[r] = sb.toString();
            t += parts[r].length();
        }
        String s = parts[123];
        int v = 0, idx = -1;
        for (int i = 0; i < s.length(); i++) {
            char c = s.charAt(i);
            if (c == ',' || c == '[') {
                int j = i + 1, val = 0;
                while (j < s.length() && Character.isDigit(s.charAt(j))) { val = val * 10 + (s.charAt(j) - '0'); j++; }
                idx++;
                if (idx == 3) { v = val; break; }
            }
        }
        System.out.printf("t=%d v=%d%n", t, v);
    }
}
