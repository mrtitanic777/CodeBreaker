import java.util.function.Function;
import java.util.function.Supplier;

/** Lambdas, one feature: a lambda held in a variable, called, passed to a method, returned from one, and capturing a local. */
public class LambdasBasic {
    static int twice(Function<Integer, Integer> f, int x) { return f.apply(f.apply(x)); }

    static Function<Integer, Integer> adder(int k) { return x -> x + k; }

    public static void main(String[] args) {
        Function<Integer, Integer> inc = x -> x + 1;
        System.out.println(inc.apply(41));
        System.out.println(twice(inc, 5));
        Function<Integer, Integer> add10 = adder(10);
        System.out.println(add10.apply(5));
        int base = 100;
        Supplier<Integer> s = () -> base + 7;
        System.out.println(s.get());
        Runnable r = () -> System.out.println("ran " + base);
        r.run();
    }
}
