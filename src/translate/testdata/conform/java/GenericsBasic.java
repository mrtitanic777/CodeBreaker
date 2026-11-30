/** Generics, one feature: a generic class with a type parameter used for a field, an argument and a result; a generic method. */
public class GenericsBasic {
    static class Box<T> {
        private T value;
        Box(T value) { this.value = value; }
        T get() { return value; }
        void set(T v) { value = v; }
    }

    static class Pair<A, B> {
        final A first;
        final B second;
        Pair(A first, B second) { this.first = first; this.second = second; }
    }

    static <T> T identity(T x) { return x; }

    public static void main(String[] args) {
        Box<String> s = new Box<String>("text");
        Box<Integer> i = new Box<Integer>(41);
        i.set(i.get() + 1);
        System.out.println(s.get() + " " + i.get());
        Pair<String, Integer> p = new Pair<String, Integer>("n", 7);
        System.out.println(p.first + p.second);
        System.out.println(identity("same") + " " + identity(5));
    }
}
