using System;

// Records, one feature: positional components, the properties, ToString, Equals and GetHashCode by value, a method.
public record Point(int X, int Y)
{
    public int Sum() { return X + Y; }
}

public record Named(string Name, int Count);

public static class Program
{
    public static void Main()
    {
        Point a = new Point(1, 2);
        Point b = new Point(1, 2);
        Point c = new Point(3, 4);
        Console.WriteLine(a);
        Console.WriteLine(a.X + " " + a.Y + " " + a.Sum());
        Console.WriteLine(a.Equals(b) + " " + a.Equals(c) + " " + ReferenceEquals(a, b));
        Console.WriteLine(a.GetHashCode() == b.GetHashCode());
        Named n = new Named("bolt", 40);
        Console.WriteLine(n);
        Console.WriteLine(n.Name + n.Count);
    }
}
