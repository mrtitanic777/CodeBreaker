// Classes and inheritance: constructor chaining, field initialisation order, protected state, super calls.
public class Inheritance {
    static class Animal {
        protected String name;
        protected int legs = 4;
        Animal(String name) {
            this.name = name;
            System.out.println("Animal(" + name + ")");
        }
        String describe() { return name + " has " + legs + " legs"; }
    }

    static class Bird extends Animal {
        private boolean flies;
        Bird(String name, boolean flies) {
            super(name);
            this.legs = 2;
            this.flies = flies;
            System.out.println("Bird(" + name + ")");
        }
        @Override
        String describe() { return super.describe() + (flies ? " and flies" : " and walks"); }
    }

    static class Penguin extends Bird {
        Penguin() {
            super("penguin", false);
            System.out.println("Penguin()");
        }
    }

    public static void main(String[] args) {
        Animal a = new Animal("dog");
        System.out.println(a.describe());
        Bird b = new Bird("sparrow", true);
        System.out.println(b.describe());
        Animal p = new Penguin();
        System.out.println(p.describe());
        System.out.println(p instanceof Bird);
        System.out.println(a instanceof Bird);
    }
}
