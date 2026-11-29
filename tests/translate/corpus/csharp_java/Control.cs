// Control: loops, branches, switch on an int and on a string, nested loops with break and continue, recursion, arrays and a jagged array.
using System;

namespace Corpus.Control
{
    public static class Program
    {
        static int Fib(int n)
        {
            if (n < 2) return n;
            return Fib(n - 1) + Fib(n - 2);
        }

        static string Kind(int k)
        {
            switch (k)
            {
                case 1: return "one";
                case 2:
                case 3: return "few";
                default: return "many";
            }
        }

        static int Code(string s)
        {
            switch (s)
            {
                case "a": return 10;
                case "b": return 20;
                default: return -1;
            }
        }

        public static void Main()
        {
            int total = 0;
            for (int i = 0; i < 10; i++)
            {
                if (i % 2 == 0) continue;
                if (i > 7) break;
                total += i;
            }
            Console.WriteLine(total);
            int n = 0;
            while (n < 100) n = n * 2 + 1;
            Console.WriteLine(n);
            do { n -= 30; } while (n > 0);
            Console.WriteLine(n);
            for (int i = 0; i < 8; i++) Console.Write(Fib(i) + " ");
            Console.WriteLine();
            Console.WriteLine(Kind(1) + Kind(3) + Kind(9));
            Console.WriteLine(Code("a") + Code("b") + Code("zz"));
            int[] squares = new int[6];
            for (int i = 0; i < squares.Length; i++) squares[i] = i * i;
            int sum = 0;
            foreach (int s in squares) sum += s;
            Console.WriteLine(sum);
            int[][] grid = new int[3][];
            for (int r = 0; r < 3; r++)
            {
                grid[r] = new int[r + 1];
                for (int c = 0; c <= r; c++) grid[r][c] = r * 10 + c;
            }
            Console.WriteLine(grid[2][1] + grid[1][0]);
            bool flag = total > 5 && n < 0;
            Console.WriteLine(flag);
            Console.WriteLine(total == 16 ? "sixteen" : "other");
        }
    }
}
