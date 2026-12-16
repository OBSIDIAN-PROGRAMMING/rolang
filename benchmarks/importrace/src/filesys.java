import java.io.*;
import java.nio.file.*;
import java.util.*;
import java.util.stream.*;
public class filesys {
    public static void main(String[] args) throws Exception {
        Path dir = Path.of(args[0]);
        List<String> names;
        try (Stream<Path> st = Files.list(dir)) {
            names = st.map(p -> p.getFileName().toString())
                      .filter(n -> !n.startsWith(".")).collect(Collectors.toList());
        }
        long t = 0;
        for (int rep = 0; rep < 8; rep++)
            for (String n : names)
                t += Files.readAllBytes(dir.resolve(n)).length;
        System.out.printf("t=%d n=%d%n", t, names.size());
    }
}
