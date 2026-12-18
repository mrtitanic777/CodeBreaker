"""The Translate sample's program: a sieve, a greatest common divisor and a small class. CodeBreaker proves a translation of a Python
module by running its zero-argument run_* functions in CPython and in the translation and comparing their answers."""


def sieve(limit):
    marks = [True] * (limit + 1)
    primes = []
    for i in range(2, limit + 1):
        if marks[i]:
            primes.append(i)
            j = i * i
            while j <= limit:
                marks[j] = False
                j = j + i
    return primes


def gcd(a, b):
    while b != 0:
        a, b = b, a % b
    return a


class Counter:
    def __init__(self, start):
        self.count = start

    def step(self, by):
        self.count = (self.count + by) % 1000
        return self.count


def run_primes():
    return sieve(50)


def run_gcd():
    return [gcd(48, 18), gcd(17, 5), gcd(100, 75)]


def run_counter():
    c = Counter(990)
    c.step(5)
    return c.step(7)
