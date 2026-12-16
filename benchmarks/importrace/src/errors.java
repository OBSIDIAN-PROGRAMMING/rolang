public class errors {
    public static void main(String[] args) {
        for (int i = 0; i < 200000; i++)
            System.err.printf("error[file]: bad %d %d%n", i, i);
    }
}
