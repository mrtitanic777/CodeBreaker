// Virtual dispatch: overriding, calls through a base reference, an overridden method reached from the base's template method, super calls.
public class VirtualDispatch {
    static abstract class Shape {
        abstract double area();
        String name() { return "shape"; }
        String report() { return name() + " area " + (int) (area() * 100); }
    }

    static class Square extends Shape {
        double side;
        Square(double side) { this.side = side; }
        double area() { return side * side; }
        @Override
        String name() { return "square"; }
    }

    static class Circle extends Shape {
        double r;
        Circle(double r) { this.r = r; }
        double area() { return 3.14 * r * r; }
        @Override
        String name() { return "circle"; }
    }

    static class Unit extends Square {
        Unit() { super(1); }
        @Override
        String name() { return "unit " + super.name(); }
    }

    public static void main(String[] args) {
        Shape[] shapes = { new Square(2), new Circle(1), new Unit() };
        for (Shape s : shapes) System.out.println(s.report());
        Shape s = shapes[2];
        System.out.println(s.name());
        System.out.println(((Square) s).side);
    }
}
