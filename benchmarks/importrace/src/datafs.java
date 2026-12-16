import java.io.*;
import java.nio.file.*;
public class datafs {
    public static void main(String[] args) throws Exception {
        long tot = 0, usum = 0, rows = 0;
        boolean first = true;
        for (String line : Files.readAllLines(Path.of("/tmp/importrace_data.csv"))) {
            if (first) { first = false; continue; }
            String[] p = line.split(",", -1);
            if (p.length < 3) continue;
            usum += Long.parseLong(p[1].trim());
            tot += Long.parseLong(p[2].trim());
            rows++;
        }
        double avg = rows > 0 ? (double) usum / (double) rows : 0.0;
        System.out.printf("rows=%d total=%d avg2=%.2f%n", rows, tot, avg);
    }
}
