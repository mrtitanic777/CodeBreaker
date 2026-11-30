// Strings, chars and floating point in C#: concatenation, indexing, Substring, StringBuilder, interpolation, double and float printing, formatting, NaN.
using System;
using System.Text;

public static class Program
{
    public static void Main()
    {
        string s = "Hello, World";
        Console.WriteLine(s.Length + " " + s[4] + " " + s.IndexOf("World") + " " + s.IndexOf('z'));
        Console.WriteLine(s.Substring(7) + "|" + s.Substring(0, 5) + "|" + s.ToUpper());
        Console.WriteLine("a" + 1 + 2 + " " + (1 + 2) + "a" + 'b' + (char)('b' + 1));
        Console.WriteLine(string.Compare("abc", "abd") + " " + ("abc" == "ab" + "c") + " " + "b".CompareTo("a"));
        var sb = new StringBuilder();
        for (int i = 0; i < 5; i++) sb.Append(i).Append(',');
        sb.Length--;
        Console.WriteLine(sb);
        string[] parts = "x,y,,z".Split(',');
        Console.WriteLine(parts.Length + " " + (parts[2] == "") + " " + string.Join("-", parts));
        int n = 7;
        Console.WriteLine($"n={n} sq={n * n} half={n / 2.0}");
        double d = 0.5;
        Console.WriteLine(d + " " + 1.0 / 4 + " " + 100.0 + " " + 1.0 / 3 + " " + 0.1 + 0.2);
        float f = 1.5f;
        Console.WriteLine(f + " " + f * 2 + " " + (0.1f + 0.2f));
        Console.WriteLine((int)3.99 + " " + (int)-3.99 + " " + (long)2.5e10);
        double zero = 0.0;
        Console.WriteLine(double.IsPositiveInfinity(1 / zero) + " " + double.IsNegativeInfinity(-1 / zero) + " " + double.IsNaN(zero / zero));
        Console.WriteLine((double.NaN == double.NaN) + " " + double.IsNaN(zero / zero));
        Console.WriteLine(Math.Sqrt(16.0) + " " + Math.Floor(-2.5) + " " + Math.Round(2.5) + " " + Math.Round(3.5));
        Console.WriteLine((2.0 / 3).ToString("F3") + " " + 255.ToString("X") + " " + 1234567.891.ToString("N1"));
        Console.WriteLine("tab\there \"quoted\" back\\slash");
    }
}
