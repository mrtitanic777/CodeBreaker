"""Lists and dicts: append and pop, slicing, aliasing, comprehensions, dictionary updates."""


def run_alias():
    a = [5, 3, 9, 1]
    b = a
    b.append(7)
    return a


def run_copy_sort():
    a = [5, 3, 9, 1]
    c = a[:]
    c.sort()
    return [a[0], c[0], c[3], len(c), sum(c)]


def run_slice():
    a = [5, 3, 9, 1, 7]
    a.pop()
    return a[1:3]


def run_comprehension():
    return [x * x for x in range(6) if x % 2 == 0]


def run_dict():
    d = {"a": 1, "b": 2}
    d["a"] = (d["a"] + 10) % 1000
    return [d["a"], d["b"], len(d), d.get("z", -1)]


def run_dict_keys():
    d = {"a": 1}
    d["b"] = 2
    keys = []
    for k in d:
        keys.append(k)
    return keys

