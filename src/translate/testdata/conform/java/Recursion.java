// Recursion: factorial, Fibonacci, mutual recursion, Towers of Hanoi counting moves, recursion over an array, a few thousand frames deep.
public class Recursion {
    static long fact(int n) { return n <= 1 ? 1 : n * fact(n - 1); }

    static int fib(int n) { return n < 2 ? n : fib(n - 1) + fib(n - 2); }

    static boolean even(int n) { return n == 0 || odd(n - 1); }

    static boolean odd(int n) { return n != 0 && even(n - 1); }

    static int hanoi(int n, char from, char to, char via) {
        if (n == 0) return 0;
        return hanoi(n - 1, from, via, to) + 1 + hanoi(n - 1, via, to, from);
    }

    static int sum(int[] a, int i) { return i == a.length ? 0 : a[i] + sum(a, i + 1); }

    static int depth(int n) { return n == 0 ? 0 : 1 + depth(n - 1); }

    public static void main(String[] args) {
        System.out.println(fact(20));
        System.out.println(fib(20));
        System.out.println(even(10) + " " + odd(7) + " " + even(7));
        System.out.println(hanoi(10, 'a', 'c', 'b'));
        System.out.println(sum(new int[] { 1, 2, 3, 4, 5 }, 0));
        System.out.println(depth(3000));
    }
}
