/** Anonymous classes, one feature: an interface and an abstract class implemented on the spot, one capturing a local. */
public class AnonymousClassBasic {
    interface Greeter { String greet(String who); }

    static abstract class Counter {
        int count;
        abstract int step();
        int next() { count += step(); return count; }
    }

    public static void main(String[] args) {
        String prefix = "hello, ";
        Greeter g = new Greeter() {
            public String greet(String who) { return prefix + who; }
        };
        System.out.println(g.greet("world"));
        Counter c = new Counter() {
            int step() { return 3; }
        };
        c.next();
        System.out.println(c.next());
    }
}
