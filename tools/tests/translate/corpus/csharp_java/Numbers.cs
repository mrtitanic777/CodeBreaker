// Numbers: int and long wrapping, shifts, char arithmetic, integer division and remainder of negatives, compound assignment, casts between integer types.
using System;

namespace Corpus.Numbers
{
    public static class Program
    {
        public static void Main()
        {
            int big = int.MaxValue;
            big += 1;
            Console.WriteLine(big);
            long wide = long.MaxValue;
            wide++;
            Console.WriteLine(wide);
            Console.WriteLine(1 << 33);
            Console.WriteLine(-17 >> 2);
            Console.WriteLine(-17 / 5);
            Console.WriteLine(-17 % 5);
            char c = 'a';
            c += (char)2;
            Console.WriteLine(c);
            Console.WriteLine(c + 1);
            Console.WriteLine((char)(c + 1));
            short s = 32767;
            s++;
            Console.WriteLine(s);
            sbyte b = 127;
            b++;
            Console.WriteLine(b);
            int x = 7;
            x *= 3;
            x -= 4;
            x /= 2;
            x %= 5;
            x <<= 4;
            x ^= 0x55;
            Console.WriteLine(x);
            long big2 = 3000000000L;
            Console.WriteLine((int)big2);
            Console.WriteLine(Math.Abs(-12) + Math.Max(3, 9) + Math.Min(4, 2));
            int h = 17;
            for (int i = 0; i < 10; i++) h = h * 31 + i;
            Console.WriteLine(h);
        }
    }
}
