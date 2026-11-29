"""Exceptions: raise and except, the language's own errors, a handler that returns, an exception left to an outer handler."""


def risky(n: int) -> int:
    if n < 0:
        raise ValueError("negative")
    if n == 0:
        raise KeyError("zero")
    return (n % 100) * 2


def attempt(n: int) -> str:
    try:
        return "ok " + str(risky(n))
    except ValueError:
        return "value"
    except KeyError:
        return "key"


def outer(n: int) -> str:
    try:
        try:
            return "inner " + str(risky(n))
        except ValueError:
            raise KeyError("rethrown")
    except KeyError:
        return "outer caught"


def run_attempts():
    return [attempt(4), attempt(-3), attempt(0)]


def run_nested():
    return [outer(5), outer(-1), outer(0)]


def run_index():
    xs = [1, 2]
    try:
        return xs[5]
    except IndexError:
        return -1


def run_divide():
    zero = len(["x"]) - 1
    try:
        return 5 // zero
    except ZeroDivisionError:
        return -2
