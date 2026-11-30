// Nested and static members in C#: a static field and constructor, a nested class, a static nested use, a static class of helpers, constants, readonly.
using System;

public class Registry
{
    public static int Created;
    public static readonly int[] Table;
    public const int Base = 100;
    private readonly int _id;

    static Registry()
    {
        Table = new int[4];
        for (int i = 0; i < Table.Length; i++) Table[i] = i * 3;
        Console.WriteLine("static ctor");
    }

    public Registry() { _id = ++Created; }

    public class Entry
    {
        public int Value;
        public Entry(int v) { Value = v; }
        public int Plus(Registry r) { return Value + r._id; }
    }

    public static class Helper
    {
        public static int Triple(int x) { return x * 3; }
    }

    public int Id { get { return _id; } }
}

public static class Program
{
    public static void Main()
    {
        Console.WriteLine("main");
        Registry a = new Registry(), b = new Registry();
        Console.WriteLine(Registry.Created + " " + a.Id + " " + b.Id);
        Registry.Entry e = new Registry.Entry(Registry.Base);
        Console.WriteLine(e.Plus(a) + " " + e.Plus(b));
        Console.WriteLine(Registry.Helper.Triple(Registry.Table[3]));
    }
}
