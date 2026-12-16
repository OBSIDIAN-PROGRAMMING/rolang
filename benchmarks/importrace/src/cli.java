public class cli {
    public static void main(String[] args) {
        String target = "";
        String env = "staging";
        boolean force = false;
        if (args.length > 1 && args[0].equals("push")) target = args[1];
        for (int i = 2; i < args.length; i++) {
            if (args[i].equals("--force")) force = true;
            else if (args[i].equals("--env") && i + 1 < args.length) env = args[++i];
            else if (args[i].startsWith("--env=")) env = args[i].substring(6);
        }
        System.out.printf("%s %s %s%n", target, env, force);
    }
}
