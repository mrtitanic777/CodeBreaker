// Arrays, fixed and dynamic: default values, length, copy, aliasing, a growing list, removal, iteration, sorting.
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;

public class ArraysDynamic {
    public static void main(String[] args) {
        int[] a = new int[5];
        for (int i = 0; i < a.length; i++) a[i] = i * i;
        int[] alias = a;
        alias[0] = 99;
        int[] copy = Arrays.copyOf(a, 7);
        copy[1] = -1;
        System.out.println(a[0] + " " + a[1] + " " + copy.length + " " + copy[6]);
        boolean[] flags = new boolean[2];
        String[] names = new String[2];
        double[] ds = new double[1];
        System.out.println(flags[0] + " " + names[1] + " " + ds[0]);
        int[] init = { 5, 3, 9, 1 };
        Arrays.sort(init);
        System.out.println(Arrays.toString(init));
        List<String> list = new ArrayList<String>();
        for (int i = 0; i < 4; i++) list.add("item" + i);
        list.remove(1);
        list.add(0, "first");
        System.out.println(list + " " + list.size() + " " + list.contains("item2") + " " + list.indexOf("item3"));
        int total = 0;
        for (String s : list) total += s.length();
        System.out.println(total);
        long[] big = new long[3];
        big[2] = 1L << 33;
        System.out.println(big[2] + " " + big.length);
    }
}
