import java.util.*;
public class uuid {
    public static void main(String[] args) {
        long t = 0, v = 0;
        for (int i = 0; i < 1000000; i++) {
            String u = UUID.randomUUID().toString();
            if (u.charAt(14) == '4') t++;
            char c = u.charAt(19);
            if (c == '8' || c == '9' || c == 'a' || c == 'b') v++;
            t += u.length();
        }
        System.out.printf("t=%d v=%d%n", t, v);
    }
}
