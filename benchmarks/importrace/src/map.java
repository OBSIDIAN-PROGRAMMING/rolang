import java.util.*;
public class map {
    public static void main(String[] args) {
        String[] keys = new String[300000];
        for (int i = 0; i < 300000; i++) keys[i] = "key" + i;
        Map<String, Integer> m = new HashMap<>();
        for (int i = 0; i < 300000; i++) m.put(keys[i], i);
        long s = 0;
        for (String k : keys) s += m.getOrDefault(k, -1);
        System.out.printf("s=%d%n", s);
    }
}
