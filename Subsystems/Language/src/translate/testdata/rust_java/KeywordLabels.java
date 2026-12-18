public class KeywordLabels {
    public static void main(String[] args) {
        int total = 0;
        loop:
        for (int i = 0; i < 5; i++) {
            for (int j = 0; j < 5; j++) {
                if (j == 3) continue loop;
                if (i == 3) break loop;
                total += i * 10 + j;
            }
        }
        System.out.println(total);
        static_:
        while (true) {
            total++;
            if (total > 100) break static_;
        }
        System.out.println(total);
        block: {
            if (total > 5) break block;
            System.out.println("not reached");
        }
        System.out.println("done");
    }
}
