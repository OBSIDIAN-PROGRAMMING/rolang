public class netty {
    static long parseIpv4(String s) {
        long v = 0;
        int part = 0;
        for (int i = 0; i <= s.length(); i++) {
            if (i == s.length() || s.charAt(i) == '.') { v = (v << 8) | part; part = 0; }
            else part = part * 10 + (s.charAt(i) - '0');
        }
        return v;
    }
    static int cidrPrefix(String s) {
        int slash = s.indexOf('/');
        if (slash < 0) return 32;
        return Integer.parseInt(s.substring(slash + 1));
    }
    static boolean inSubnet(String ip, String cidr) {
        int slash = cidr.indexOf('/');
        int pref = slash >= 0 ? Integer.parseInt(cidr.substring(slash + 1)) : 32;
        String base = slash >= 0 ? cidr.substring(0, slash) : cidr;
        long mask = pref == 0 ? 0L : (0xFFFFFFFFL << (32 - pref)) & 0xFFFFFFFFL;
        return (parseIpv4(ip) & mask) == (parseIpv4(base) & mask);
    }
    static boolean isPrivate(String s) {
        long v = parseIpv4(s);
        int a = (int)(v >> 24), b = (int)((v >> 16) & 0xFF);
        return a == 0 || a == 10 || a == 127 || (a == 100 && (b & 0xC0) == 64)
            || (a == 169 && b == 254) || (a == 172 && (b & 0xF0) == 16) || (a == 192 && b == 168);
    }
    public static void main(String[] args) {
        long t = 0;
        for (int i = 0; i < 20000; i++) {
            t += parseIpv4("10.20.30.40");
            t += cidrPrefix("192.168.1.0/24");
            if (inSubnet("10.9.8.7", "10.0.0.0/8")) t += 1;
            if (isPrivate("172.16.5.4")) t += 2;
        }
        System.out.printf("t=%d%n", t);
    }
}
