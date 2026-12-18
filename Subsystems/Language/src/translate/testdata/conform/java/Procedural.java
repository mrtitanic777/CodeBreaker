/** Procedural code in a class of static members: recursion, loops with break, a switch without fall-through, int and long, && and ||. */
public class Procedural {
    static int counter = 5;
    static long total = 0;

    static int gcd(int a, int b) {
        while (b != 0) {
            int t = a % b;
            a = b;
            b = t;
        }
        return a;
    }

    static int fib(int n) { return n < 2 ? n : fib(n - 1) + fib(n - 2); }
    static long fact(int n) { return n <= 1 ? 1 : n * fact(n - 1); }

    static int collatz(int n) {
        int steps = 0;
        while (n != 1) {
            if (n % 2 == 0) n = n / 2;
            else n = 3 * n + 1;
            steps++;
        }
        return steps;
    }

    static int classify(int n) {
        switch (n) {
        case 0: return 10;
        case 1:
        case 2: return 20;
        case 3: return 30;
        default: return 40;
        }
    }

    static boolean isPrime(int n) {
        if (n < 2) return false;
        for (int i = 2; i * i <= n; i++)
            if (n % i == 0) return false;
        return true;
    }

    static int digits(int n) {
        int count = 0;
        do {
            count++;
            n /= 10;
        } while (n > 0);
        return count;
    }

    static void bump(int by) {
        counter += by;
        total += counter;
    }

    public static void main(String[] args) {
        System.out.println("gcd=" + gcd(84, 36) + " fib=" + fib(15) + " fact=" + fact(20));
        System.out.println("collatz(27)=" + collatz(27));
        for (int i = 0; i < 5; i++) System.out.print(classify(i) + " ");
        System.out.println();
        int primes = 0;
        for (int n = 1; n <= 50; n++)
            if (isPrime(n)) primes++;
        System.out.println("primes=" + primes + " digits=" + digits(0) + " " + digits(98765));
        for (int i = 1; i <= 4; i++) bump(i);
        System.out.println("counter=" + counter + " total=" + total);
        int k = 0;
        while (true) {
            k += 7;
            if (k > 40 && k % 2 == 0 || k > 100) break;
        }
        System.out.println("k=" + k);
        boolean ok = counter > 3 && total > 10;
        System.out.println("ok=" + ok);
    }
}
