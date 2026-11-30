// Operator overloading: arithmetic, comparison, unary minus, an implicit conversion, an explicit conversion, increment, equality.
using System;

public struct Vec
{
    public int X, Y;
    public Vec(int x, int y) { X = x; Y = y; }
    public static Vec operator +(Vec a, Vec b) { return new Vec(a.X + b.X, a.Y + b.Y); }
    public static Vec operator -(Vec a, Vec b) { return new Vec(a.X - b.X, a.Y - b.Y); }
    public static Vec operator -(Vec a) { return new Vec(-a.X, -a.Y); }
    public static Vec operator *(Vec a, int k) { return new Vec(a.X * k, a.Y * k); }
    public static bool operator ==(Vec a, Vec b) { return a.X == b.X && a.Y == b.Y; }
    public static bool operator !=(Vec a, Vec b) { return !(a == b); }
    public static bool operator <(Vec a, Vec b) { return a.X * a.X + a.Y * a.Y < b.X * b.X + b.Y * b.Y; }
    public static bool operator >(Vec a, Vec b) { return b < a; }
    public static Vec operator ++(Vec a) { return new Vec(a.X + 1, a.Y + 1); }
    public static implicit operator Vec(int n) { return new Vec(n, n); }
    public static explicit operator int(Vec v) { return v.X + v.Y; }
    public override bool Equals(object o) { return o is Vec v && this == v; }
    public override int GetHashCode() { return X * 31 + Y; }
    public override string ToString() { return "(" + X + "," + Y + ")"; }
}

public static class Program
{
    public static void Main()
    {
        Vec a = new Vec(1, 2), b = new Vec(3, 4);
        Console.WriteLine(a + b);
        Console.WriteLine(b - a);
        Console.WriteLine(-a);
        Console.WriteLine(a * 3);
        Console.WriteLine((a == b) + " " + (a != b) + " " + (a < b) + " " + (a > b));
        Vec c = 5;
        Console.WriteLine(c);
        Console.WriteLine((int)b);
        c++;
        Console.WriteLine(c);
        Console.WriteLine(a.Equals(new Vec(1, 2)));
        Vec d = a;
        d += b;
        Console.WriteLine(d + " " + a);
    }
}
