// Multidimensional arrays: rectangular and jagged, default fill, row aliasing, a transpose, a clone that is shallow, three dimensions.
public class ArraysMulti {
    public static void main(String[] args) {
        int[][] grid = new int[3][4];
        for (int r = 0; r < 3; r++)
            for (int c = 0; c < 4; c++) grid[r][c] = r * 10 + c;
        System.out.println(grid.length + " " + grid[0].length + " " + grid[2][3]);
        int[][] t = new int[4][3];
        for (int r = 0; r < 3; r++)
            for (int c = 0; c < 4; c++) t[c][r] = grid[r][c];
        System.out.println(t[3][2] + " " + t[1][0]);
        int[][] jag = new int[3][];
        for (int i = 0; i < 3; i++) {
            jag[i] = new int[i + 1];
            for (int j = 0; j <= i; j++) jag[i][j] = i + j;
        }
        int sum = 0;
        for (int[] row : jag) for (int v : row) sum += v;
        System.out.println(sum + " " + jag[2].length);
        int[] row = grid[1];
        row[0] = -5;
        System.out.println(grid[1][0]);
        int[][] shallow = grid.clone();
        shallow[0][0] = 77;
        System.out.println(grid[0][0]);
        char[][] board = new char[2][2];
        board[1][1] = 'x';
        System.out.println((int) board[0][0] + " " + board[1][1]);
        double[][][] cube = new double[2][2][2];
        cube[1][1][1] = 1.5;
        System.out.println(cube[1][1][1] + cube[0][0][0]);
    }
}
