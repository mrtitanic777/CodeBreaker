// Generics with constraints: a generic class with a where clause, a generic method, an interface constraint, new(), default(T), a generic struct.
using System;
using System.Collections.Generic;

public interface IShape { double Area(); }

public class Sq : IShape
{
    public double S;
    public Sq() { S = 1; }
    public Sq(double s) { S = s; }
    public double Area() { return S * S; }
}

public class Stack<T>
{
    private readonly List<T> _items = new List<T>();
    public void Push(T t) { _items.Add(t); }
    public T Pop()
    {
        T t = _items[_items.Count - 1];
        _items.RemoveAt(_items.Count - 1);
        return t;
    }
    public int Count { get { return _items.Count; } }
}

public struct Pair<A, B>
{
    public A First;
    public B Second;
    public Pair(A a, B b) { First = a; Second = b; }
}

public static class Program
{
    static T Max<T>(T a, T b) where T : IComparable<T> { return a.CompareTo(b) >= 0 ? a : b; }
    static double Total<T>(List<T> xs) where T : IShape
    {
        double t = 0;
        foreach (T x in xs) t += x.Area();
        return t;
    }
    static T Make<T>() where T : new() { return new T(); }
    static string Dflt<T>() { return default(T) == null ? "null" : default(T).ToString(); }

    public static void Main()
    {
        Stack<int> s = new Stack<int>();
        s.Push(1);
        s.Push(2);
        s.Push(3);
        Console.WriteLine(s.Pop() + " " + s.Pop() + " " + s.Count);
        Console.WriteLine(Max(3, 9) + " " + Max("pear", "apple"));
        List<Sq> list = new List<Sq> { new Sq(2), new Sq(3), Make<Sq>() };
        Console.WriteLine(Total(list));
        Pair<string, int> p = new Pair<string, int>("k", 5);
        Console.WriteLine(p.First + p.Second);
        Console.WriteLine(Dflt<string>() + " " + Dflt<int>());
        Dictionary<string, int> d = new Dictionary<string, int>();
        d["a"] = 1;
        d["a"] += 4;
        Console.WriteLine(d["a"] + " " + d.ContainsKey("b"));
    }
}
