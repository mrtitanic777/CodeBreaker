// params arguments and arrays in C#: params with zero, some, and an array; rectangular multidimensional arrays; jagged arrays; array covariance default values.
using System;

public static class Program
{
    static int Sum(params int[] xs)
    {
        int t = 0;
        foreach (int x in xs) t += x;
        return t;
    }

    static string Join(string sep, params string[] parts) { return string.Join(sep, parts); }

    public static void Main()
    {
        Console.WriteLine(Sum() + " " + Sum(1) + " " + Sum(1, 2, 3) + " " + Sum(new int[] { 10, 20 }));
        Console.WriteLine(Join("+", "a", "b", "c") + "|" + Join("+"));
        int[,] grid = new int[3, 4];
        for (int r = 0; r < 3; r++)
            for (int c = 0; c < 4; c++) grid[r, c] = r * 10 + c;
        Console.WriteLine(grid.GetLength(0) + " " + grid.GetLength(1) + " " + grid[2, 3] + " " + grid.Length);
        int[][] jag = new int[3][];
        for (int i = 0; i < 3; i++)
        {
            jag[i] = new int[i + 1];
            for (int j = 0; j <= i; j++) jag[i][j] = i + j;
        }
        int sum = 0;
        foreach (int[] row in jag) foreach (int v in row) sum += v;
        Console.WriteLine(sum + " " + jag[2].Length);
        int[] a = { 5, 3, 9, 1 };
        Array.Sort(a);
        Console.WriteLine(string.Join(",", a));
        bool[] flags = new bool[2];
        string[] names = new string[2];
        Console.WriteLine(flags[0] + " " + (names[1] == null) + " " + (new double[1])[0]);
        int[,,] cube = new int[2, 2, 2];
        cube[1, 1, 1] = 8;
        Console.WriteLine(cube[1, 1, 1] + cube[0, 0, 0]);
    }
}
