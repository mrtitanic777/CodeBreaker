// Structs by value: copy on assignment, copy on call, mutation through a ref parameter, a struct in an array, a struct inside a class, a nested struct.
using System;

public struct Pt
{
    public int X, Y;
    public Pt(int x, int y) { X = x; Y = y; }
    public void Move(int dx) { X += dx; }
}

public struct Seg
{
    public Pt A, B;
    public int Len() { return B.X - A.X; }
}

public class Holder
{
    public Pt P;
}

public static class Program
{
    static void Bump(Pt p) { p.X += 100; }
    static void BumpRef(ref Pt p) { p.X += 100; }
    static Pt Make(int x) { return new Pt(x, x); }

    public static void Main()
    {
        Pt a = new Pt(1, 2);
        Pt b = a;
        b.X = 10;
        Console.WriteLine(a.X + " " + b.X);
        Bump(a);
        Console.WriteLine(a.X);
        BumpRef(ref a);
        Console.WriteLine(a.X);
        Pt[] arr = new Pt[3];
        arr[1].X = 7;
        Pt c = arr[1];
        c.X = 8;
        Console.WriteLine(arr[0].X + " " + arr[1].X + " " + c.X);
        Holder h = new Holder();
        h.P.X = 5;
        Pt copy = h.P;
        copy.X = 6;
        Console.WriteLine(h.P.X + " " + copy.X);
        Seg s = new Seg();
        s.A = new Pt(1, 1);
        s.B = Make(9);
        Seg t = s;
        t.B.X = 20;
        Console.WriteLine(s.Len() + " " + t.Len());
        a.Move(1);
        Console.WriteLine(a.X);
    }
}
