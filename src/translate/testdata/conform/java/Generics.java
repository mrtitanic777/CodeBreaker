// Generics: a generic class, a generic method, a bounded type parameter, a generic interface with an anonymous implementation.
import java.util.ArrayList;
import java.util.List;

public class Generics {
    static class Box<T> {
        private T value;
        Box(T value) { this.value = value; }
        T get() { return value; }
        void set(T v) { value = v; }
    }

    interface Mapper<A, B> { B apply(A a); }

    static <T extends Comparable<T>> T max(List<T> items) {
        T best = items.get(0);
        for (T t : items) if (t.compareTo(best) > 0) best = t;
        return best;
    }

    static <A, B> List<B> map(List<A> in, Mapper<A, B> f) {
        List<B> out = new ArrayList<B>();
        for (A a : in) out.add(f.apply(a));
        return out;
    }

    public static void main(String[] args) {
        Box<String> s = new Box<String>("text");
        Box<Integer> i = new Box<Integer>(41);
        i.set(i.get() + 1);
        System.out.println(s.get() + " " + i.get());
        List<Integer> nums = new ArrayList<Integer>();
        nums.add(3);
        nums.add(9);
        nums.add(4);
        System.out.println(max(nums));
        List<String> names = new ArrayList<String>();
        names.add("pear");
        names.add("apple");
        System.out.println(max(names));
        List<String> shown = map(nums, new Mapper<Integer, String>() {
            public String apply(Integer n) { return "#" + n; }
        });
        System.out.println(shown);
    }
}
