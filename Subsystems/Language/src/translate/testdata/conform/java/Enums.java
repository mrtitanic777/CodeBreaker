// Enums: constants with fields and methods, ordinal and name, values(), a switch over the constants, constant-specific methods.
public class Enums {
    enum Planet {
        MERCURY(3), VENUS(6), EARTH(6);
        private final int radius;
        Planet(int radius) { this.radius = radius; }
        int radius() { return radius; }
    }

    enum Op {
        ADD { int apply(int a, int b) { return a + b; } },
        MUL { int apply(int a, int b) { return a * b; } };
        abstract int apply(int a, int b);
    }

    static String kind(Planet p) {
        switch (p) {
            case MERCURY: return "hot";
            case VENUS: return "very hot";
            default: return "home";
        }
    }

    public static void main(String[] args) {
        for (Planet p : Planet.values()) System.out.println(p + " " + p.ordinal() + " " + p.radius() + " " + kind(p));
        System.out.println(Planet.valueOf("EARTH").name());
        System.out.println(Op.ADD.apply(3, 4) + " " + Op.MUL.apply(3, 4));
        System.out.println(Planet.EARTH == Planet.valueOf("EARTH"));
        System.out.println(Planet.VENUS.compareTo(Planet.EARTH) < 0);
    }
}
