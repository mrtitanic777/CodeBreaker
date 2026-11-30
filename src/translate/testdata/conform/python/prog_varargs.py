"""Default arguments and keyword calls: a default value, a positional override, keyword arguments in and out of order."""


def area(w: int, h: int = 1, scale: int = 1) -> int:
    return w * h * scale


def run_keywords():
    return [area(2), area(2, 3), area(2, 3, 4), area(2, scale=5), area(h=4, w=3)]
