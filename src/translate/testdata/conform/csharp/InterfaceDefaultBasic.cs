using System;

// Interfaces with default and static methods, one feature: a default method used as it is and overridden, a static method on the interface.
public interface IShape
{
    double Area();
    string Describe() { return "shape of area " + Area(); }
    static IShape Unit() { return new Square(1); }
}

public class Square : IShape
{
    public readonly int Side;
    public Square(int side) { Side = side; }
    public double Area() { return Side * Side; }
}

public class Circle : IShape
{
    public double Area() { return 3; }
    public string Describe() { return "circle"; }
}

public static class Program
{
    public static void Main()
    {
        IShape a = new Square(3);
        IShape b = new Circle();
        Console.WriteLine(a.Describe());
        Console.WriteLine(b.Describe());
        Console.WriteLine(IShape.Unit().Describe());
    }
}
