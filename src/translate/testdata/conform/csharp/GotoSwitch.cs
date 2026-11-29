// Goto and switch in C#: goto to a label, goto case, switch on a string, case guards, a switch expression, a loop built from goto.
using System;

public static class Program
{
    static string Kind(int n)
    {
        switch (n)
        {
            case 1:
                Console.Write("one ");
                goto case 2;
            case 2:
                Console.Write("two ");
                break;
            case 3:
            case 4:
                Console.Write("three-four ");
                break;
            default:
                Console.Write("other ");
                break;
        }
        return "done";
    }

    static int Classify(string s)
    {
        switch (s)
        {
            case "alpha": return 1;
            case "beta": return 2;
            default: return -1;
        }
    }

    static string Size(int n) => n switch
    {
        < 0 => "negative",
        0 => "zero",
        < 10 => "small",
        _ => "large"
    };

    public static void Main()
    {
        for (int i = 0; i <= 5; i++) Console.WriteLine(i + ": " + Kind(i));
        Console.WriteLine(Classify("beta") + " " + Classify("x"));
        Console.WriteLine(Size(-5) + " " + Size(0) + " " + Size(7) + " " + Size(70));
        int n = 0;
        again:
        n += 3;
        if (n < 10) goto again;
        Console.WriteLine(n);
        for (int r = 0; r < 4; r++)
        {
            for (int c = 0; c < 4; c++)
            {
                if (r * c == 6) goto found;
            }
        }
        Console.WriteLine("none");
        goto end;
        found:
        Console.WriteLine("found");
        end:
        Console.WriteLine("end");
    }
}
