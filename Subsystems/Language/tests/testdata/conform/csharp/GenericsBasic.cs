using System;

// Generics, one feature: a generic class with a type parameter used for a field, an argument and a result; a generic method.
public class Box<T>
{
    private T value;
    public Box(T value) { this.value = value; }
    public T Get() { return value; }
    public void Set(T v) { value = v; }
}

public class Pair<A, B>
{
    public readonly A First;
    public readonly B Second;
    public Pair(A first, B second) { First = first; Second = second; }
}

public static class Program
{
    static T Identity<T>(T x) { return x; }

    public static void Main()
    {
        Box<string> s = new Box<string>("text");
        Box<int> i = new Box<int>(41);
        i.Set(i.Get() + 1);
        Console.WriteLine(s.Get() + " " + i.Get());
        Pair<string, int> p = new Pair<string, int>("n", 7);
        Console.WriteLine(p.First + p.Second);
        Console.WriteLine(Identity("same") + " " + Identity(5));
    }
}
