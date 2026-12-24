"""Lambdas: a lambda as a sort key, a lambda that negates the key."""


def run_sort_key():
    words = ["pear", "fig", "banana", "kiwi"]
    return sorted(words, key=lambda w: len(w))


def run_sort_last_letter():
    words = ["pear", "fig", "banana", "kiwi"]
    return sorted(words, key=lambda w: w[-1])


def run_sort_by_negative_length():
    words = ["pear", "fig", "banana", "kiwi"]
    return sorted(words, key=lambda w: -len(w))
