import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
public class hashit {
    public static void main(String[] args) throws Exception {
        byte[] chunk = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"
            .getBytes(StandardCharsets.UTF_8);
        long t = 0;
        for (int i = 0; i < 6000; i++) {
            MessageDigest md = MessageDigest.getInstance("SHA-256");
            for (int j = 0; j < 200; j++) md.update(chunk);
            String hx = java.util.HexFormat.of().formatHex(md.digest());
            t += hx.length() + hx.charAt(0);
        }
        System.out.printf("t=%d%n", t);
    }
}
