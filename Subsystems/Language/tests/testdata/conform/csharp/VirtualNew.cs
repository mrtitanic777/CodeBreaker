// Classes, inheritance and virtual dispatch in C#: virtual and override, abstract, base calls, method hiding with new, is and as, interface implementation.
using System;

public interface IName { string Name(); }

public abstract class Animal : IName
{
    public int Legs = 4;
    protected Animal(string n) { _n = n; Console.WriteLine("Animal(" + n + ")"); }
    private readonly string _n;
    public virtual string Sound() { return "..."; }
    public string Name() { return _n; }
    public string Hide() { return "animal-hide"; }
    public abstract string Kind();
}

public class Dog : Animal
{
    public Dog() : base("dog") { Console.WriteLine("Dog()"); }
    public override string Sound() { return "woof"; }
    public override string Kind() { return "mammal"; }
    public new string Hide() { return "dog-hide"; }
}

public class Puppy : Dog
{
    public override string Sound() { return base.Sound() + "!"; }
}

public static class Program
{
    public static void Main()
    {
        Animal a = new Puppy();
        Console.WriteLine(a.Sound() + " " + a.Kind() + " " + a.Name() + " " + a.Legs);
        Console.WriteLine(a.Hide() + " " + ((Dog)a).Hide());
        Console.WriteLine((a is Dog) + " " + (a is Puppy) + " " + ((a as Puppy) != null));
        IName n = a;
        Console.WriteLine(n.Name());
        Animal[] zoo = { new Dog(), new Puppy() };
        foreach (Animal z in zoo) Console.WriteLine(z.Sound());
    }
}
