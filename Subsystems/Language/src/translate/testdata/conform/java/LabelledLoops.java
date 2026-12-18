// Labelled break and continue: leaving an outer loop, continuing an outer loop, a labelled block, loops of every kind.
public class LabelledLoops {
    public static void main(String[] args) {
        int found = -1;
        outer:
        for (int i = 2; i < 50; i++) {
            for (int j = 2; j < i; j++) {
                if (i % j == 0) continue outer;
            }
            if (i > 40) {
                found = i;
                break outer;
            }
        }
        System.out.println(found);
        int count = 0;
        rows:
        for (int r = 0; r < 5; r++) {
            for (int c = 0; c < 5; c++) {
                if (c > r) continue rows;
                if (r == 4) break rows;
                count++;
            }
        }
        System.out.println(count);
        block: {
            if (count > 3) break block;
            System.out.println("not printed");
        }
        int w = 0;
        loop:
        while (true) {
            w++;
            do {
                w += 10;
                if (w > 50) break loop;
            } while (w % 3 != 0);
        }
        System.out.println(w);
    }
}
