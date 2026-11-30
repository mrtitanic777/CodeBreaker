/** Interfaces with default and static methods, one feature: a default method used as it is and overridden, a static method on the interface. */
public class InterfaceDefaultBasic {
    interface Shape {
        double area();
        default String describe() { return "shape of area " + area(); }
        static Shape unit() { return new Square(1); }
    }

    static class Square implements Shape {
        final int side;
        Square(int side) { this.side = side; }
        public double area() { return side * side; }
    }

    static class Circle implements Shape {
        public double area() { return 3; }
        public String describe() { return "circle"; }
    }

    public static void main(String[] args) {
        Shape a = new Square(3);
        Shape b = new Circle();
        System.out.println(a.describe());
        System.out.println(b.describe());
        System.out.println(Shape.unit().describe());
    }
}
