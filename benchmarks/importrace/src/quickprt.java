import java.util.*;
public class quickprt {
    public static void main(String[] args) {
        List<String> parts = new ArrayList<>(300000);
        for (int i = 0; i < 300000; i++)
            parts.add(String.format("%08d|%x|%.2f|%d", i, i, i * 0.5, i));
        long t = 0;
        for (String p : parts) t += p.length();
        System.out.printf("t=%d%n", t);
    }
}
