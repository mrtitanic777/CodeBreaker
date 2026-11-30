"""Strings: length, indexing, slicing, searching, case, splitting and joining, replace, comparison, characters."""


def run_lengths():
    s = "Hello, World"
    return [len(s), s.find("World"), s.find("z"), s.count("l")]


def run_slices():
    s = "Hello, World"
    return [s[4], s[-1], s[7:], s[:5], s[::-1]]


def run_case():
    s = "Hello, World"
    return [s.upper(), s.lower(), "ab" * 3, "banana".replace("a", "o")]


def run_split_join():
    parts = "x,y,,z".split(",")
    return parts


def run_joined():
    parts = "x,y,,z".split(",")
    return "-".join(parts) + "|" + "  trim me ".strip()


def run_compare():
    return ["abc" < "abd", "b" > "a", "abc" == "ab" + "c", "x".isalpha(), "7".isdigit(), "ell" in "hello"]


def run_codes():
    out = []
    for c in "abc":
        out.append(ord(c))
    return out
