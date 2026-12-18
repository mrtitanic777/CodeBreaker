"""Module-level state: initial values, order of initialisation, a constant table read by functions."""

a = 5
b = a * 2
LABEL = "g" + str(b)
LIMIT = 1 << 35
TABLE = [1, 2, 4, 8]


def table_sum() -> int:
    t = 0
    for v in TABLE:
        t += v
    return t


def run_numbers():
    return [a, b, LIMIT, table_sum()]


def run_label():
    return LABEL
