/** Records, one feature: components, the accessors, toString, equals and hashCode by value, a method. */
public class RecordsBasic {
    record Point(int x, int y) {
        int sum() { return x + y; }
    }

    record Named(String name, int count) {}

    public static void main(String[] args) {
        Point a = new Point(1, 2);
        Point b = new Point(1, 2);
        Point c = new Point(3, 4);
        System.out.println(a);
        System.out.println(a.x() + " " + a.y() + " " + a.sum());
        System.out.println(a.equals(b) + " " + a.equals(c) + " " + (a == b));
        System.out.println(a.hashCode() == b.hashCode());
        Named n = new Named("bolt", 40);
        System.out.println(n);
        System.out.println(n.name() + n.count());
    }
}
