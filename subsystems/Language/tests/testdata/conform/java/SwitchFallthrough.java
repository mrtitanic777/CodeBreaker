// Switch: fallthrough between cases, a default in the middle, a switch on a string, a switch on a char, several labels for one body.
public class SwitchFallthrough {
    static String levels(int n) {
        String out = "";
        switch (n) {
            case 1:
                out += "one ";
            case 2:
                out += "two ";
                break;
            case 3:
                out += "three ";
            default:
                out += "other ";
            case 4:
                out += "four ";
        }
        return out.trim();
    }

    static int word(String s) {
        switch (s) {
            case "alpha": return 1;
            case "beta": return 2;
            default: return -1;
        }
    }

    static String letter(char c) {
        switch (c) {
            case 'a': case 'e': case 'i': case 'o': case 'u': return "vowel";
            case ' ': return "space";
            default: return "consonant";
        }
    }

    public static void main(String[] args) {
        for (int i = 0; i <= 5; i++) System.out.println(i + ": " + levels(i));
        System.out.println(word("alpha") + " " + word("beta") + " " + word("gamma"));
        System.out.println(letter('e') + " " + letter('z') + " " + letter(' '));
    }
}
