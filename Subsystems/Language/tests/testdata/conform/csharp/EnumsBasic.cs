using System;

// Enums, one feature: constants, ToString, the underlying number, Enum.GetValues, a switch over an enum.
public enum Color { Red, Green, Blue }

public enum Planet { Small = 1, Big = 10 }

public static class Program
{
    static string Describe(Color c)
    {
        switch (c)
        {
            case Color.Red: return "warm";
            case Color.Green: return "natural";
            default: return "cool";
        }
    }

    public static void Main()
    {
        foreach (Color c in Enum.GetValues(typeof(Color))) Console.WriteLine(c + " " + (int)c + " " + Describe(c));
        Color x = Color.Green;
        Console.WriteLine(x == Color.Green);
        foreach (Planet p in Enum.GetValues(typeof(Planet))) Console.WriteLine(p + " " + (int)p);
    }
}
