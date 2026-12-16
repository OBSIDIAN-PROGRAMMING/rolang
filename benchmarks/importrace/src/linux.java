public class linux {
    public static void main(String[] args) throws Exception {
        long s = 0;
        for (int i = 0; i < 500; i++)
            s += new ProcessBuilder("/bin/true").start().waitFor();
        System.out.printf("s=%d%n", s);
    }
}
