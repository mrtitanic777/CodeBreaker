// Delegates, lambdas and closures: a named delegate, Func and Action, capture of a loop variable and a local, a multicast delegate, a returned closure.
using System;
using System.Collections.Generic;

public delegate int Op(int a, int b);

public static class Program
{
    static int Apply(Op f, int a, int b) { return f(a, b); }
    static int Add(int a, int b) { return a + b; }

    static Func<int> Counter()
    {
        int n = 0;
        return () => ++n;
    }

    public static void Main()
    {
        Console.WriteLine(Apply(Add, 2, 3) + " " + Apply((a, b) => a * b, 4, 5));
        Func<int> c1 = Counter(), c2 = Counter();
        c1();
        c1();
        Console.WriteLine(c1() + " " + c2());
        var actions = new List<Action>();
        for (int i = 0; i < 3; i++)
        {
            int j = i;
            actions.Add(() => Console.WriteLine("action " + j));
        }
        foreach (var a in actions) a();
        int total = 0;
        Action<int> acc = x => total += x;
        acc(5);
        acc(6);
        Console.WriteLine(total);
        Action multi = null;
        multi += () => Console.Write("a ");
        multi += () => Console.Write("b ");
        multi();
        Console.WriteLine();
        Func<int, Func<int, int>> curried = p => q => p * 10 + q;
        Console.WriteLine(curried(4)(2));
    }
}
