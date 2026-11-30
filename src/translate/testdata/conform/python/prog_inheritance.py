"""Classes and inheritance: constructor chaining through the base class, inherited fields and methods, an overriding method that calls the base's."""


class Animal:
    def __init__(self, name: str, legs: int):
        self.name = name
        self.legs = legs

    def describe(self) -> str:
        return self.name + " has " + str(self.legs) + " legs"


class Bird(Animal):
    def __init__(self, name: str, flies: bool):
        Animal.__init__(self, name, 2)
        self.flies = flies

    def describe(self) -> str:
        base = Animal.describe(self)
        if self.flies:
            return base + " and flies"
        return base + " and walks"


class Penguin(Bird):
    def __init__(self):
        Bird.__init__(self, "penguin", False)


def run_describe():
    return [Animal("dog", 4).describe(), Bird("sparrow", True).describe(), Penguin().describe()]


def run_legs():
    return [Penguin().legs, Animal("cat", 4).legs, Bird("owl", True).legs]
