// Global (static) state: initial values, initialisation order between fields, updates from several methods, a static final constant.
public class Globals {
    static int a = 5;
    static int b = a * 2;
    static String label = "g" + b;
    static final long LIMIT = 1L << 35;
    static double ratio;
    static boolean ready;
    static int[] log = new int[3];
    static int top;

    static void push(int v) { log[top++] = v; }

    static void bump() {
        a++;
        b += a;
        ready = a > 5;
    }

    public static void main(String[] args) {
        System.out.println(a + " " + b + " " + label + " " + LIMIT);
        System.out.println(ratio + " " + ready + " " + top);
        bump();
        bump();
        push(a);
        push(b);
        System.out.println(a + " " + b + " " + ready + " " + top + " " + log[0] + " " + log[1] + " " + log[2]);
    }
}
