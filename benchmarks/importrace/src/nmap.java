import java.util.*;
public class nmap {
    public static void main(String[] args) throws Exception {
        Process p = new ProcessBuilder("nmap", "-p", "22,80,443", "--open", "-T4", "127.0.0.1").redirectErrorStream(true).start();
        String out = new String(p.getInputStream().readAllBytes());
        p.waitFor();
        System.out.printf("p22=%s p80=%s p443=%s len=%s%n",
            out.contains("22/tcp"), out.contains("80/tcp"), out.contains("443/tcp"), !out.isEmpty());
    }
}
