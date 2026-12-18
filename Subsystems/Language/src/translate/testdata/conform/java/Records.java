// Records, data compared by value: accessors, equals and hashCode, toString, a nested record, a compact constructor that validates.
public class Records {
    record Point(int x, int y) {
        Point {
            if (x < 0) throw new IllegalArgumentException("x");
        }
        int dist() { return Math.abs(x) + Math.abs(y); }
        Point plus(Point o) { return new Point(x + o.x, y + o.y); }
    }

    record Line(Point from, Point to) {}

    public static void main(String[] args) {
        Point a = new Point(1, 2);
        Point b = new Point(1, 2);
        Point c = a.plus(new Point(3, 4));
        System.out.println(a);
        System.out.println(a.equals(b) + " " + (a == b) + " " + a.equals(c));
        System.out.println(c.x() + " " + c.y() + " " + c.dist());
        Line l = new Line(a, c);
        System.out.println(l);
        System.out.println(a.hashCode() == b.hashCode());
        try {
            new Point(-1, 0);
        } catch (IllegalArgumentException e) {
            System.out.println("rejected " + e.getMessage());
        }
    }
}
