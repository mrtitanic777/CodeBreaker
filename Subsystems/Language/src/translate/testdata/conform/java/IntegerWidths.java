// Integer widths and signedness: narrowing casts, sign extension, char as an unsigned 16-bit value, byte arithmetic promoted to int.
public class IntegerWidths {
    public static void main(String[] args) {
        int big = 300;
        byte b = (byte) big;
        short s = (short) 70000;
        char c = (char) 65601;
        long l = 1L << 40;
        System.out.println(b + " " + s + " " + (int) c + " " + l);
        byte neg = (byte) 200;
        System.out.println(neg + " " + (neg & 0xff) + " " + (neg >> 1) + " " + (neg >>> 1));
        char ch = 'A';
        ch += 2;
        System.out.println(ch + " " + (ch + 1) + " " + (char) (ch + 1));
        int i = (int) 3000000000L;
        System.out.println(i);
        long widened = Integer.MIN_VALUE;
        System.out.println(widened + " " + (widened - 1));
        short x = 32767;
        x++;
        System.out.println(x);
        System.out.println((byte) 127 + (byte) 1);
        System.out.println(Integer.MAX_VALUE + " " + Long.MAX_VALUE + " " + Short.MIN_VALUE + " " + Byte.MIN_VALUE);
    }
}
