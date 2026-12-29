public class Test {
    static int sum(int n) { int t = 0; for (int i = 1; i <= n; i++) t += i; return t; }
    static int mix(int a, int b) { return (a * 31 - b / 3) % 1000 ^ (a << 4); }
    static int square(int x) { return x * x; }
    static int squares(int n) { int t = 0; for (int i = 1; i <= n; i++) t += square(i); return t; }
    static int fib(int n) { return n < 2 ? n : fib(n - 1) + fib(n - 2); }

    static class Counter {
        int total;
        void add(int x) { total += x; }
        int step() { return 1; }
    }
    static class Double extends Counter {
        @Override int step() { return 2; }
    }
    static int count(int n) {
        Counter c = new Double();
        for (int i = 0; i < n; i++) c.add(c.step());
        return c.total;
    }
}
