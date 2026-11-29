"""Refused: a float, a dict and a class, each in its own function."""


def half(n):
    return n / 2


def run_float():
    return half(5)


def run_dict():
    d = {"a": 1}
    return d["a"]
