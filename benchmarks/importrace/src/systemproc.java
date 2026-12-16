import java.nio.file.*;
public class systemproc {
    public static void main(String[] args) {
        long t = 0;
        Path base = Path.of("/tmp/a/b");
        for (int i = 0; i < 600000; i++) {
            Path joined = base.resolve("file" + i + ".txt");
            t += joined.toString().length()
               + joined.getParent().toString().length()
               + joined.getFileName().toString().length();
        }
        System.out.printf("t=%d%n", t);
    }
}
