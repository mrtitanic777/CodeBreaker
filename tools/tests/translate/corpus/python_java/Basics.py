"""Basics: integer arithmetic with Python's floor division and modulo, loops, functions, strings, lists, and an answer that is an exception."""


def square(n):
    return n * n


def gcd(a, b):
    while b != 0:
        t = a % b
        a = b
        b = t
    return a


def run_sum():
    t = 0
    for i in range(10):
        if i % 3 == 0:
            t += square(i) * 2
    return t


def run_floor():
    return (-7) // 2 * 100 + (-7) % 3 * 10 + 7 // (-2)


def run_gcd():
    return gcd(1071, 462)


def run_text():
    s = "abc"
    return s.upper() + str(len(s)) + "!"


def run_list():
    out = []
    for x in range(6):
        out.append(x * x)
    return out


def run_words():
    words = []
    words.append("a")
    words.append("bb")
    words.append("ccc")
    out = []
    for w in words:
        out.append(w.upper())
    return out


def run_flag():
    n = 17
    return n % 2 == 1 and n > 10


def run_longest():
    best = 0
    for n in range(1, 30):
        c = n % 7 + n // 5
        if c > best:
            best = c
    return max(best, 5) + abs(-3) + min(4, 9)


def run_zero():
    return 1 // (len("") + 0)
