// Errors: a custom exception class, throw, try/catch/finally, nested handlers, a finally that runs on return, and an exception that crosses a method.
using System;

namespace Corpus.Errors
{
    public class InsufficientFunds : Exception
    {
        public int Short { get; private set; }

        public InsufficientFunds(string message, int shortBy) : base(message)
        {
            Short = shortBy;
        }
    }

    public class Account
    {
        private int balance;

        public Account(int opening)
        {
            balance = opening;
        }

        public int Balance { get { return balance; } }

        public void Withdraw(int amount)
        {
            if (amount > balance) throw new InsufficientFunds("need more", amount - balance);
            balance -= amount;
        }
    }

    public static class Program
    {
        static int Guarded(Account a, int amount)
        {
            try
            {
                a.Withdraw(amount);
                return 1;
            }
            catch (InsufficientFunds e)
            {
                Console.WriteLine("caught " + e.Message + " by " + e.Short);
                return 0;
            }
            finally
            {
                Console.WriteLine("finally " + amount);
            }
        }

        public static void Main()
        {
            Account a = new Account(100);
            Console.WriteLine(Guarded(a, 30));
            Console.WriteLine(Guarded(a, 500));
            Console.WriteLine(a.Balance);
            try
            {
                try
                {
                    throw new InvalidOperationException("inner");
                }
                finally
                {
                    Console.WriteLine("inner finally");
                }
            }
            catch (InvalidOperationException)
            {
                Console.WriteLine("outer caught");
            }
            int[] data = new int[2];
            try
            {
                data[5] = 1;
            }
            catch (IndexOutOfRangeException)
            {
                Console.WriteLine("index");
            }
            try
            {
                int zero = data[0];
                Console.WriteLine(10 / zero);
            }
            catch (DivideByZeroException)
            {
                Console.WriteLine("divide");
            }
        }
    }
}
