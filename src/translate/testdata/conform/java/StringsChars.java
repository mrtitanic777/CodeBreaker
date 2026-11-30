// Strings and chars: concatenation with numbers and chars, indexing, substring, search, comparison, StringBuilder, case, split and join, escapes.
public class StringsChars {
    public static void main(String[] args) {
        String s = "Hello, World";
        System.out.println(s.length() + " " + s.charAt(4) + " " + s.indexOf("World") + " " + s.indexOf('z'));
        System.out.println(s.substring(7) + "|" + s.substring(0, 5));
        System.out.println(s.toUpperCase() + " " + s.toLowerCase());
        System.out.println("a" + 1 + 2 + " " + (1 + 2) + "a" + 'b' + (char) ('b' + 1));
        System.out.println("abc".equals("ab" + "c") + " " + "abc".compareTo("abd") + " " + "b".compareTo("a"));
        StringBuilder sb = new StringBuilder();
        for (int i = 0; i < 5; i++) sb.append(i).append(',');
        sb.setLength(sb.length() - 1);
        System.out.println(sb.reverse());
        String csv = "x,y,,z";
        String[] parts = csv.split(",");
        System.out.println(parts.length + " " + parts[2].isEmpty() + " " + String.join("-", parts));
        System.out.println("  trim me ".trim() + "|" + "banana".replace('a', 'o'));
        char c = 'x';
        System.out.println(Character.isLetter(c) + " " + Character.isDigit(c) + " " + (int) Character.toUpperCase(c));
        System.out.println("tab\there \"quoted\" back\\slash");
        System.out.println("é".length());
    }
}
