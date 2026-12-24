using System;

// Structs, one feature: a value type with fields and a method, copied on assignment and on a call (the copy is changed, the original is not), and a struct in an array.
public struct Point
{
    public int X;
    public int Y;
    public Point(int x, int y) { X = x; Y = y; }
    public int Sum() { return X + Y; }
}

public static class Program
{
    static void Bump(Point p) { p.X += 100; Console.WriteLine("inside " + p.X); }

    public static void Main()
    {
        Point a = new Point(1, 2);
        Point b = a;
        b.X = 10;
        Console.WriteLine(a.X + " " + b.X + " " + a.Sum() + " " + b.Sum());
        Bump(a);
        Console.WriteLine(a.X);
        Point[] ps = new Point[2];
        ps[0] = a;
        ps[0].Y = 50;
        Console.WriteLine(a.Y + " " + ps[0].Y + " " + ps[1].X);
    }
}
