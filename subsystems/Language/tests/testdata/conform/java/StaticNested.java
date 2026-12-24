// Nested and static members: a static counter, a static initialiser, an inner class using the outer instance, a static nested class, a local class.
public class StaticNested {
    static int created;
    static final int[] TABLE;

    static {
        TABLE = new int[4];
        for (int i = 0; i < TABLE.length; i++) TABLE[i] = i * 3;
        System.out.println("static init");
    }

    private int id;

    StaticNested() { id = ++created; }

    class Inner {
        int twice() { return id * 2; }
    }

    static class Helper {
        static int triple(int x) { return x * 3; }
    }

    Inner inner() { return new Inner(); }

    public static void main(String[] args) {
        StaticNested a = new StaticNested();
        StaticNested b = new StaticNested();
        System.out.println(created + " " + a.id + " " + b.id);
        System.out.println(a.inner().twice() + " " + b.new Inner().twice());
        System.out.println(Helper.triple(TABLE[3]));
        class Local {
            int plus(int x) { return x + created; }
        }
        System.out.println(new Local().plus(10));
    }
}
