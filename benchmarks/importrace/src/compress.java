import java.io.*;
import java.util.*;
import java.util.zip.*;
public class compress {
    public static void main(String[] args) throws Exception {
        byte[] msg = "hello hello hello, compressible world! ".repeat(200)
            .getBytes(java.nio.charset.StandardCharsets.UTF_8);
        long ok = 0, t = 0;
        for (int i = 0; i < 8000; i++) {
            Deflater def = new Deflater();
            def.setInput(msg); def.finish();
            byte[] comp = new byte[msg.length + 1024];
            int clen = def.deflate(comp); def.end();
            String enc = Base64.getEncoder().encodeToString(Arrays.copyOf(comp, clen));
            byte[] raw = Base64.getDecoder().decode(enc);
            Inflater inf = new Inflater();
            inf.setInput(raw);
            byte[] back = new byte[msg.length];
            int blen = inf.inflate(back); inf.end();
            t += blen;
            if (Arrays.equals(back, msg)) ok++;
        }
        System.out.printf("ok=%d t=%d%n", ok, t);
    }
}
