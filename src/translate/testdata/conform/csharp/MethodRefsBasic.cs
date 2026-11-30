using System;

// Method groups, one feature: a static method, and a method of an object, each used as a function value.
public class Shifter
{
    private int offset;
    public Shifter(int offset) { this.offset = offset; }
    public int Shift(int x) { return x + offset; }
}

public static class Program
{
    static int Square(int x) { return x * x; }

    static int Apply(Func<int, int> f, int x) { return f(x); }

    public static void Main()
    {
        Func<int, int> sq = Square;
        Console.WriteLine(sq(7));
        Console.WriteLine(Apply(Square, 9));
        Shifter m = new Shifter(5);
        Func<int, int> sh = m.Shift;
        Console.WriteLine(sh(1));
        Console.WriteLine(Apply(m.Shift, 10));
    }
}
