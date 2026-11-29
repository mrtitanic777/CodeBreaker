// Interfaces: several implementations, a default method, a static method, an interface that extends another, calls through the interface type.
public class Interfaces {
    interface Named { String name(); }
    interface Greeter extends Named {
        default String greet() { return "hello, " + name(); }
        static Greeter of(String n) { return () -> n; }
    }
    interface Counter { int next(); }

    static class English implements Greeter {
        public String name() { return "world"; }
    }

    static class French implements Greeter {
        public String name() { return "monde"; }
        public String greet() { return "bonjour, " + name(); }
    }

    static class Ticker implements Counter {
        private int n;
        public int next() { return ++n; }
    }

    static int sum(Counter c, int times) {
        int total = 0;
        for (int i = 0; i < times; i++) total += c.next();
        return total;
    }

    public static void main(String[] args) {
        Greeter[] gs = { new English(), new French(), Greeter.of("lambda") };
        for (Greeter g : gs) System.out.println(g.greet());
        System.out.println(sum(new Ticker(), 5));
        Named n = gs[0];
        System.out.println(n.name());
    }
}
