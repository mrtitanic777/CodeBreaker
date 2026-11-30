/** One-dimensional arrays of int, long and boolean: made with a size and with values, indexed, measured, passed to and returned from methods, in a static field, for-each, sorted in place. */
public class ArrayLoops {
    static int[] table = {4, 8, 15, 16, 23, 42};
    static int calls = 0;

    static int sum(int[] a) {
        int total = 0;
        for (int x : a) total += x;
        return total;
    }

    static void sort(int[] a) {
        calls++;
        for (int i = 0; i < a.length; i++)
            for (int j = 0; j + 1 < a.length - i; j++)
                if (a[j] > a[j + 1]) {
                    int t = a[j];
                    a[j] = a[j + 1];
                    a[j + 1] = t;
                }
    }

    static int[] prefix(int[] a) {
        int[] p = new int[a.length];
        int run = 0;
        for (int i = 0; i < a.length; i++) {
            run += a[i];
            p[i] = run;
        }
        return p;
    }

    static int countPrimes(int limit) {
        boolean[] composite = new boolean[limit + 1];
        int count = 0;
        for (int i = 2; i <= limit; i++) {
            if (!composite[i]) {
                count++;
                for (int j = i * 2; j <= limit; j += i) composite[j] = true;
            }
        }
        return count;
    }

    public static void main(String[] args) {
        int[] data = {5, 3, 9, 1, 7};
        sort(data);
        for (int i = 0; i < data.length; i++) System.out.print(data[i] + " ");
        System.out.println();
        System.out.println("sum=" + sum(data) + " table=" + sum(table));
        int[] p = prefix(table);
        System.out.println("last=" + p[p.length - 1] + " first=" + p[0]);
        long[] big = new long[3];
        big[0] = 1;
        for (int i = 1; i < big.length; i++) big[i] = big[i - 1] * 100000;
        System.out.println(big[2]);
        int[] alias = data;
        alias[0] = 100;
        System.out.println(data[0] + " " + calls);
        System.out.println("primes=" + countPrimes(100));
    }
}
