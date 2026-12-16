import java.nio.charset.StandardCharsets;
import java.security.SecureRandom;
import javax.crypto.*;
import javax.crypto.spec.*;
public class ninja {
    public static void main(String[] args) throws Exception {
        SecretKeyFactory skf = SecretKeyFactory.getInstance("PBKDF2WithHmacSHA256");
        byte[] key = skf.generateSecret(new PBEKeySpec("race-passphrase-1".toCharArray(),
            "RoLang ninja_crypt v1".getBytes(StandardCharsets.UTF_8), 100000, 256)).getEncoded();
        SecretKeySpec skey = new SecretKeySpec(key, "ChaCha20");
        byte[] msg = new byte[1024];
        byte[] pat = "0123456789abcdef".getBytes(StandardCharsets.UTF_8);
        for (int i = 0; i < 64; i++) System.arraycopy(pat, 0, msg, i*16, 16);
        SecureRandom rnd = new SecureRandom();
        long t = 0;
        byte[] nonce = new byte[12];
        for (int i = 0; i < 3000; i++) {
            rnd.nextBytes(nonce);
            Cipher enc = Cipher.getInstance("ChaCha20-Poly1305");
            enc.init(Cipher.ENCRYPT_MODE, skey, new IvParameterSpec(nonce));
            byte[] ct = enc.doFinal(msg);
            Cipher dec = Cipher.getInstance("ChaCha20-Poly1305");
            dec.init(Cipher.DECRYPT_MODE, skey, new IvParameterSpec(nonce));
            byte[] pt = dec.doFinal(ct);
            t += pt.length;
            if (java.util.Arrays.equals(pt, msg)) t++;
        }
        System.out.printf("t=%d%n", t);
    }
}
