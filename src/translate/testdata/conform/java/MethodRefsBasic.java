import java.util.function.Function;

/** Method references, one feature: a static method, and a method of an object, each used as a function value. */
public class MethodRefsBasic {
    static int square(int x) { return x * x; }

    int offset;

    MethodRefsBasic(int offset) { this.offset = offset; }

    int shift(int x) { return x + offset; }

    static int apply(Function<Integer, Integer> f, int x) { return f.apply(x); }

    public static void main(String[] args) {
        Function<Integer, Integer> sq = MethodRefsBasic::square;
        System.out.println(sq.apply(7));
        System.out.println(apply(MethodRefsBasic::square, 9));
        MethodRefsBasic m = new MethodRefsBasic(5);
        Function<Integer, Integer> sh = m::shift;
        System.out.println(sh.apply(1));
        System.out.println(apply(m::shift, 10));
    }
}
