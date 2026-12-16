import java.nio.file.*;
public class io {
    public static void main(String[] args) throws Exception {
        long s = 0;
        for (String line : Files.readAllLines(Path.of(args[0]))) {
            line = line.trim();
            if (!line.isEmpty()) s += Long.parseLong(line);
        }
        System.out.printf("s=%d%n", s);
    }
}
