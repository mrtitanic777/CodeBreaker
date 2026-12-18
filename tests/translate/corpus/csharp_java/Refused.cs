// Refused: a program the Java back ends must decline with reasons, one for each member: a struct, an unsigned integer, a Dictionary and a double in a string.
using System;
using System.Collections.Generic;

namespace Corpus.Refused
{
    public struct Point
    {
        public int X, Y;
    }

    public static class Program
    {
        static uint Unsigned()
        {
            uint u = 7;
            return u;
        }

        static int Ordered()
        {
            Dictionary<string, int> map = new Dictionary<string, int>();
            map["a"] = 1;
            return map["a"];
        }

        static string Floating()
        {
            double d = 1.5;
            return "d=" + d;
        }

        public static void Main()
        {
            Console.WriteLine(Unsigned() + Ordered() + Floating());
        }
    }
}
