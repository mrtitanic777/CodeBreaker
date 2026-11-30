/** Enums, one feature: constants, name, ordinal, values, a switch over an enum, a field set by the constructor, a method. */
public class EnumsBasic {
    enum Color { RED, GREEN, BLUE }

    enum Planet {
        SMALL(1), BIG(10);
        private final int size;
        Planet(int size) { this.size = size; }
        int size() { return size; }
    }

    static String describe(Color c) {
        switch (c) {
            case RED: return "warm";
            case GREEN: return "natural";
            default: return "cool";
        }
    }

    public static void main(String[] args) {
        for (Color c : Color.values()) System.out.println(c + " " + c.ordinal() + " " + c.name() + " " + describe(c));
        Color x = Color.GREEN;
        System.out.println(x == Color.GREEN);
        for (Planet p : Planet.values()) System.out.println(p + " " + p.size());
    }
}
