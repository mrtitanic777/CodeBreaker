// Closures and lambdas: capture of locals, a counter made by a factory, functions returning functions, a method reference.
import java.util.function.Function;
import java.util.function.Supplier;

public class Lambdas {
    static Supplier<Integer> counter() {
        final int[] n = { 0 };
        return () -> ++n[0];
    }

    static Function<Integer, Integer> adder(int k) { return x -> x + k; }

    static int twice(Function<Integer, Integer> f, int x) { return f.apply(f.apply(x)); }

    static int square(int x) { return x * x; }

    public static void main(String[] args) {
        Supplier<Integer> a = counter();
        Supplier<Integer> b = counter();
        a.get();
        a.get();
        System.out.println(a.get() + " " + b.get());
        Function<Integer, Integer> add5 = adder(5);
        System.out.println(add5.apply(1));
        System.out.println(twice(add5, 1));
        System.out.println(twice(Lambdas::square, 3));
        int base = 100;
        Runnable r = () -> System.out.println("base " + base);
        r.run();
        Function<Integer, Function<Integer, Integer>> curried = x -> y -> x * 10 + y;
        System.out.println(curried.apply(4).apply(2));
    }
}
