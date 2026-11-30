/** Strings held in variables, parameters, returns and a static field: concatenation with numbers and booleans, +=, length, equals, ==. */
public class StringsBasic {
    static String greeting = "hello";

    static String pad(String s, int n) {
        String r = s;
        for (int i = s.length(); i < n; i++) r += ".";
        return r;
    }

    static String describe(int n) {
        if (n % 2 == 0) return "even";
        return "odd";
    }

    static boolean same(String a, String b) { return a.equals(b); }

    public static void main(String[] args) {
        System.out.println(greeting + ", world " + 42);
        String s = pad("ab", 5);
        System.out.println(s + "|" + s.length());
        System.out.println(same("x", "x") + " " + same("x", "y"));
        String acc = "";
        for (int i = 0; i < 5; i++) acc += i;
        System.out.println(acc + " " + acc.length());
        System.out.println(describe(7) + " " + describe(10));
        String t = greeting;
        t += "!";
        System.out.println(t + " " + (t.equals(greeting)));
    }
}
