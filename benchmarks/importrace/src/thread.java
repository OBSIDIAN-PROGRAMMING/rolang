public class thread {
    static long work(long x) {
        long s = 0;
        for (long i = 0; i < x; i++) s += i % 7;
        return s;
    }
    public static void main(String[] args) throws Exception {
        Thread[] th = new Thread[8];
        long[] out = new long[8];
        for (int k = 0; k < 8; k++) {
            final int idx = k;
            th[k] = new Thread(() -> out[idx] = work(30000000L));
            th[k].start();
        }
        long s = 0;
        for (int k = 0; k < 8; k++) { th[k].join(); s += out[k]; }
        System.out.printf("s=%d%n", s);
    }
}
