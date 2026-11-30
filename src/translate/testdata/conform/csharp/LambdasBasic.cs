using System;

// Lambdas, one feature: a lambda held in a variable, called, passed to a method, returned from one, and capturing a local.
public static class Program
{
    static int Twice(Func<int, int> f, int x) { return f(f(x)); }

    static Func<int, int> Adder(int k) { return x => x + k; }

    public static void Main()
    {
        Func<int, int> inc = x => x + 1;
        Console.WriteLine(inc(41));
        Console.WriteLine(Twice(inc, 5));
        Func<int, int> add10 = Adder(10);
        Console.WriteLine(add10(5));
        int baseValue = 100;
        Func<int> s = () => baseValue + 7;
        Console.WriteLine(s());
        Action r = () => Console.WriteLine("ran " + baseValue);
        r();
    }
}
