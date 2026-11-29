"""Recursion: factorial, Fibonacci, mutual recursion, Towers of Hanoi counting moves."""


def fact(n: int) -> int:
    if n <= 1:
        return 1
    return ((n % 100) * fact(n - 1)) % 1000003


def fib(n: int) -> int:
    if n < 2:
        return 1
    return (fib(n - 1) + fib(n - 2)) % 1000003


def is_even(n: int) -> bool:
    if n <= 0:
        return True
    return is_odd(n - 1)


def is_odd(n: int) -> bool:
    if n <= 0:
        return False
    return is_even(n - 1)


def hanoi(n: int) -> int:
    if n <= 0:
        return 0
    return (2 * hanoi(n - 1) + 1) % 1000003


def run_numbers():
    return [fact(12), fib(15), hanoi(10)]


def run_mutual():
    return [is_even(10), is_odd(7), is_even(7)]

