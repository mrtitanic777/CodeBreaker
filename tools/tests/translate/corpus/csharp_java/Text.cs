// Text: string methods, StringBuilder, char tests, string equality by value, concatenation with numbers, chars and bools.
using System;
using System.Text;

namespace Corpus.Text
{
    public static class Program
    {
        public static void Main()
        {
            string s = "Hello, World";
            Console.WriteLine(s.Length);
            Console.WriteLine(s.ToUpper());
            Console.WriteLine(s.ToLower());
            Console.WriteLine(s.Substring(7));
            Console.WriteLine(s.Substring(0, 5));
            Console.WriteLine(s.IndexOf("World"));
            Console.WriteLine(s.Contains("lo, W"));
            Console.WriteLine(s.StartsWith("Hell") + " " + s.EndsWith("x"));
            Console.WriteLine(s.Replace("l", "L"));
            Console.WriteLine("  padded  ".Trim() + "|");
            string t = "Hel" + "lo, World";
            Console.WriteLine(s == t);
            Console.WriteLine(s != t);
            StringBuilder sb = new StringBuilder();
            for (int i = 0; i < 5; i++) sb.Append(i).Append(',');
            sb.Append("end");
            Console.WriteLine(sb.ToString());
            Console.WriteLine(sb.Length);
            int letters = 0, digits = 0, upper = 0;
            foreach (char ch in "a1B2c3D4!")
            {
                if (char.IsLetter(ch)) letters++;
                if (char.IsDigit(ch)) digits++;
                if (char.IsUpper(ch)) upper++;
            }
            Console.WriteLine(letters + "/" + digits + "/" + upper);
            long big = 123456789012L;
            char first = s[0];
            Console.WriteLine("n=" + 42 + " big=" + big + " first=" + first + " ok=" + true);
        }
    }
}
