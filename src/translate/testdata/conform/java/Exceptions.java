// Exceptions: throw and catch, a custom exception, finally on every path, nested try, catch order, exceptions raised by the language.
public class Exceptions {
    static class AppException extends Exception {
        final int code;
        AppException(String message, int code) {
            super(message);
            this.code = code;
        }
    }

    static int risky(int n) throws AppException {
        if (n < 0) throw new AppException("negative", n);
        if (n == 0) throw new IllegalStateException("zero");
        return n * 2;
    }

    static String attempt(int n) {
        try {
            int r = risky(n);
            return "ok " + r;
        } catch (AppException e) {
            return "app " + e.getMessage() + " " + e.code;
        } catch (RuntimeException e) {
            return "runtime " + e.getMessage();
        } finally {
            System.out.println("finally " + n);
        }
    }

    static int nested() {
        int log = 0;
        try {
            try {
                throw new RuntimeException("inner");
            } finally {
                log += 1;
            }
        } catch (RuntimeException e) {
            log += 10;
            System.out.println("caught " + e.getMessage());
        }
        return log;
    }

    static void arrayAndDivide() {
        int[] a = new int[2];
        try {
            a[2] = 1;
        } catch (ArrayIndexOutOfBoundsException e) {
            System.out.println("index");
        }
        int zero = a[0];
        try {
            System.out.println(5 / zero);
        } catch (ArithmeticException e) {
            System.out.println("divide");
        }
    }

    public static void main(String[] args) {
        System.out.println(attempt(4));
        System.out.println(attempt(-3));
        System.out.println(attempt(0));
        System.out.println(nested());
        arrayAndDivide();
    }
}
