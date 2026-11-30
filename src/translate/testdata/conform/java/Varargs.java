// Varargs: no arguments, several, an array passed as the varargs, a fixed parameter before the varargs, overload preference.
public class Varargs {
    static int sum(int... xs) {
        int t = 0;
        for (int x : xs) t += x;
        return t;
    }

    static String join(String sep, String... parts) {
        StringBuilder sb = new StringBuilder();
        for (int i = 0; i < parts.length; i++) {
            if (i > 0) sb.append(sep);
            sb.append(parts[i]);
        }
        return sb.toString();
    }

    static String which(int a, int b) { return "fixed"; }
    static String which(int... a) { return "varargs"; }

    public static void main(String[] args) {
        System.out.println(sum());
        System.out.println(sum(1));
        System.out.println(sum(1, 2, 3, 4));
        System.out.println(sum(new int[] { 10, 20 }));
        System.out.println(join("+", "a", "b", "c") + "|" + join("+"));
        System.out.println(which(1, 2) + " " + which(1) + " " + which(1, 2, 3));
    }
}
