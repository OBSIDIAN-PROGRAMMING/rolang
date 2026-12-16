import java.time.*;
import java.time.format.*;
public class time {
    public static void main(String[] args) {
        DateTimeFormatter fmt = DateTimeFormatter.ofPattern("yyyy-MM-dd HH:mm:ss")
            .withZone(ZoneOffset.UTC);
        Instant inst = Instant.ofEpochSecond(1700000000L);
        String[] parts = new String[800000];
        for (int i = 0; i < 800000; i++) parts[i] = fmt.format(inst);
        long t = 0;
        for (String p : parts) t += p.length();
        System.out.printf("t=%d%n", t);
    }
}
