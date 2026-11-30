// Properties: auto-properties, a computed property, a property with a private setter and a validating setter, an init-only property, an indexer.
using System;

public class Account
{
    public string Owner { get; init; }
    public int Balance { get; private set; }
    public int Limit { get; set; } = 100;
    public bool Overdrawn => Balance < 0;
    private int _rate;
    public int Rate
    {
        get { return _rate; }
        set { _rate = value < 0 ? 0 : value; }
    }

    public Account(string owner, int balance) { Owner = owner; Balance = balance; }

    public void Deposit(int n) { Balance += n; }

    private readonly int[] _history = new int[4];
    public int this[int i]
    {
        get { return _history[i]; }
        set { _history[i] = value; }
    }
}

public static class Program
{
    public static void Main()
    {
        var a = new Account("ann", 10) { Limit = 50 };
        a.Deposit(5);
        Console.WriteLine(a.Owner + " " + a.Balance + " " + a.Limit + " " + a.Overdrawn);
        a.Rate = -3;
        Console.WriteLine(a.Rate);
        a.Rate = 7;
        Console.WriteLine(a.Rate);
        a.Deposit(-30);
        Console.WriteLine(a.Balance + " " + a.Overdrawn);
        a[2] = 9;
        a[3] += 4;
        Console.WriteLine(a[0] + " " + a[2] + " " + a[3]);
    }
}
