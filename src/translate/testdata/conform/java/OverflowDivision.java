// Overflow and division: wraparound, truncating division and remainder with negatives, the one overflowing division, shifts and unsigned shift.
public class OverflowDivision {
    public static void main(String[] args) {
        int max = Integer.MAX_VALUE;
        System.out.println(max + 1);
        System.out.println(max * 2);
        System.out.println(Integer.MIN_VALUE - 1);
        System.out.println(-Integer.MIN_VALUE);
        int minus = -1;
        System.out.println(Integer.MIN_VALUE / minus);
        System.out.println(7 / 2 + " " + (-7) / 2 + " " + 7 / (-2) + " " + (-7) / (-2));
        System.out.println(7 % 3 + " " + (-7) % 3 + " " + 7 % (-3) + " " + (-7) % (-3));
        int one = 1;
        System.out.println(one << 31);
        System.out.println(one << 32);
        System.out.println(-16 >> 2);
        System.out.println(-16 >>> 28);
        System.out.println(-1L >>> 60);
        long m = Long.MAX_VALUE;
        System.out.println(m + 1);
        int hundred = 100000;
        System.out.println(hundred * hundred);
        System.out.println((long) hundred * hundred);
        System.out.println(5 & 3 | 8 ^ 2);
        System.out.println(~7);
    }
}
