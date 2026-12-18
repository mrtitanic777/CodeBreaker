// Integer widths, signedness and overflow in C#: unsigned types, unchecked wrap, checked overflow throwing, casts between widths, division and remainder, shifts.
using System;

public static class Program
{
    public static void Main()
    {
        byte b = 250;
        b += 10;
        int n200 = 200, n70000 = 70000;
        sbyte sb = unchecked((sbyte)n200);
        ushort us = unchecked((ushort)n70000);
        uint u = 0;
        u--;
        ulong ul = ulong.MaxValue;
        Console.WriteLine(b + " " + sb + " " + us + " " + u + " " + ul);
        int i = int.MaxValue;
        unchecked { i++; }
        Console.WriteLine(i);
        try
        {
            int j = int.MaxValue;
            checked { j++; }
            Console.WriteLine("no overflow");
        }
        catch (OverflowException) { Console.WriteLine("overflow"); }
        int m1 = -1;
        uint big = 3000000000u;
        Console.WriteLine(unchecked((uint)m1) + " " + unchecked((int)big) + " " + (long)uint.MaxValue);
        Console.WriteLine(-7 / 2 + " " + -7 % 3 + " " + 7 % -3);
        Console.WriteLine((uint)7 / 2 + " " + 4000000000u / 3);
        Console.WriteLine((-16 >> 2) + " " + (0xF0000000u >> 28) + " " + (1 << 33) + " " + (1L << 33));
        Console.WriteLine((char)('a' + 1) + " " + (int)'a' + " " + (byte)'a');
        Console.WriteLine(int.MinValue + " " + long.MinValue + " " + uint.MaxValue);
        Console.WriteLine(unchecked((byte)(b + 6)));
        short s = short.MaxValue;
        s++;
        Console.WriteLine(s);
        Console.WriteLine(0x7fffffff + 1u);
    }
}
