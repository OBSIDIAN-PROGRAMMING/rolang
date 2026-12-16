import java.net.*;
import java.net.http.*;
public class request {
    public static void main(String[] args) throws Exception {
        String url = "http://127.0.0.1:" + args[0] + "/";
        HttpClient client = HttpClient.newHttpClient();
        long t = 0;
        for (int i = 0; i < 6000; i++) {
            HttpResponse<byte[]> r = client.send(
                HttpRequest.newBuilder(URI.create(url)).build(),
                HttpResponse.BodyHandlers.ofByteArray());
            t += r.body().length;
        }
        System.out.printf("t=%d%n", t);
    }
}
