// Floating point: printing doubles and floats, integer-valued doubles, casts to int (truncation, saturation), division by zero, NaN, comparisons.
public class FloatingPoint {
    public static void main(String[] args) {
        double d = 0.5;
        System.out.println(d);
        System.out.println(1.0 / 4);
        System.out.println(100.0);
        System.out.println(2.5e10);
        System.out.println(1.0 / 3);
        float f = 1.5f;
        System.out.println(f);
        System.out.println(f * 2);
        System.out.println(0.1f + 0.2f);
        System.out.println(0.1 + 0.2);
        System.out.println((int) 3.99 + " " + (int) -3.99);
        double huge = 1e20;
        System.out.println((int) huge + " " + (long) -huge * 1000);
        double zero = 0.0;
        System.out.println(1 / zero);
        System.out.println(-1 / zero);
        System.out.println(zero / zero);
        System.out.println(Double.isNaN(zero / zero));
        double nan = zero / zero;
        System.out.println((nan == nan) + " " + (nan != nan) + " " + (nan < 1));
        System.out.println(Math.sqrt(16.0) + " " + Math.floor(-2.5) + " " + Math.round(2.5));
        System.out.println((double) 7 / 2);
        System.out.println(String.format("%.3f", 2.0 / 3));
    }
}
