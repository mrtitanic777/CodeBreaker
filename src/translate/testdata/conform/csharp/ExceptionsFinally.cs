// Exceptions in C#: catch with a filter, finally on every path, rethrow, an exception that crosses a call, a custom exception, using and Dispose order.
using System;

public class AppException : Exception
{
    public int Code;
    public AppException(string m, int code) : base(m) { Code = code; }
}

public class Res : IDisposable
{
    private readonly string _name;
    public Res(string name) { _name = name; Console.WriteLine("open " + name); }
    public void Dispose() { Console.WriteLine("close " + _name); }
}

public static class Program
{
    static int Risky(int n)
    {
        if (n < 0) throw new AppException("negative", n);
        if (n == 0) throw new InvalidOperationException("zero");
        return n * 2;
    }

    static string Attempt(int n)
    {
        try
        {
            return "ok " + Risky(n);
        }
        catch (AppException e) when (e.Code < -5)
        {
            return "very negative " + e.Code;
        }
        catch (AppException e)
        {
            return "app " + e.Message;
        }
        catch (Exception e)
        {
            return "other " + e.Message;
        }
        finally
        {
            Console.WriteLine("finally " + n);
        }
    }

    static void Rethrow()
    {
        try
        {
            try { throw new Exception("first"); }
            catch (Exception) { Console.WriteLine("inner catch"); throw; }
        }
        catch (Exception e) { Console.WriteLine("outer " + e.Message); }
    }

    public static void Main()
    {
        Console.WriteLine(Attempt(4));
        Console.WriteLine(Attempt(-3));
        Console.WriteLine(Attempt(-9));
        Console.WriteLine(Attempt(0));
        Rethrow();
        using (var a = new Res("a"))
        using (var b = new Res("b"))
        {
            Console.WriteLine("body");
        }
        try
        {
            int[] arr = new int[2];
            int i = 2;
            arr[i] = 1;
        }
        catch (IndexOutOfRangeException) { Console.WriteLine("index"); }
        try
        {
            int z = 0;
            Console.WriteLine(5 / z);
        }
        catch (DivideByZeroException) { Console.WriteLine("divide"); }
    }
}
