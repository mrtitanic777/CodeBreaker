"""Virtual dispatch: a base class method calling a method the subclasses override, a list of mixed shapes, a call to the base's version."""


class Shape:
    def area(self):
        return 0

    def name(self):
        return "shape"

    def report(self):
        return self.name() + ":" + str(self.area())


class Square(Shape):
    def __init__(self, side):
        self.side = side

    def area(self):
        return self.side * self.side

    def name(self):
        return "square"


class Rect(Shape):
    def __init__(self, w, h):
        self.w = w
        self.h = h

    def area(self):
        return self.w * self.h

    def name(self):
        return "rect"


class Unit(Square):
    def __init__(self):
        Square.__init__(self, 1)

    def name(self):
        return "unit " + Square.name(self)


def run_reports():
    shapes = [Square(3), Rect(2, 5), Unit(), Shape()]
    out = []
    for s in shapes:
        out.append(s.report())
    return out


def run_total():
    total = 0
    for s in [Square(2), Rect(3, 4), Unit()]:
        total += s.area()
    return total
