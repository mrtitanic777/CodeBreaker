"""Integer semantics: floor division and modulo with negatives, shifts, bit operations, powers, values past 32 bits."""


def run_division():
    return [7 // 2, -7 // 2, 7 // -2, -7 // -2]


def run_modulo():
    return [7 % 3, -7 % 3, 7 % -3, -7 % -3]


def run_bits():
    return [5 & 3, 5 | 3, 5 ^ 3, ~5, 1 << 10, -16 >> 2, 255 >> 4]


def run_wide():
    x = 1 << 40
    return [x, x + 1, x * 3, 2 ** 31, -(2 ** 31) - 1]


def run_abs_min_max():
    return [abs(-5), abs(5), min(3, 9, 4), max(3, 9, 4)]
