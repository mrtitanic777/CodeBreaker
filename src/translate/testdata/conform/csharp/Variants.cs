// Variants (a closed set of cases): an abstract record hierarchy matched by type patterns, a nullable, an enum with flags, is-patterns with binding.
using System;

public abstract record Expr;
public sealed record Num(int V) : Expr;
public sealed record Add(Expr L, Expr R) : Expr;
public sealed record Mul(Expr L, Expr R) : Expr;
public sealed record Neg(Expr E) : Expr;

[Flags]
public enum Perm { None = 0, Read = 1, Write = 2, Exec = 4 }

public static class Program
{
    static int Eval(Expr e)
    {
        switch (e)
        {
            case Num n: return n.V;
            case Add a: return Eval(a.L) + Eval(a.R);
            case Mul m: return Eval(m.L) * Eval(m.R);
            case Neg g: return -Eval(g.E);
            default: throw new InvalidOperationException();
        }
    }

    static string Show(Expr e)
    {
        if (e is Num n) return n.V.ToString();
        if (e is Add a) return "(" + Show(a.L) + " + " + Show(a.R) + ")";
        if (e is Mul m) return Show(m.L) + " * " + Show(m.R);
        if (e is Neg g) return "-" + Show(g.E);
        return "?";
    }

    public static void Main()
    {
        Expr e = new Add(new Num(2), new Mul(new Num(3), new Neg(new Num(4))));
        Console.WriteLine(Show(e) + " = " + Eval(e));
        Console.WriteLine(e is Add);
        Console.WriteLine(new Num(1) == new Num(1));
        int? maybe = null;
        Console.WriteLine(maybe.HasValue + " " + (maybe ?? -1));
        maybe = 5;
        Console.WriteLine(maybe.HasValue + " " + (maybe + 1));
        Perm p = Perm.Read | Perm.Write;
        Console.WriteLine(p + " " + (int)p + " " + p.HasFlag(Perm.Write) + " " + p.HasFlag(Perm.Exec));
        p &= ~Perm.Read;
        Console.WriteLine(p);
    }
}
