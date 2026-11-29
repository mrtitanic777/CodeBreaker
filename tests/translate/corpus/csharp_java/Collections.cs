// Collections: a List of ints and of objects, foreach, the indexer, Add/Insert/RemoveAt/Contains/IndexOf/Clear, a List of Lists, and a generic class.
using System;
using System.Collections.Generic;

namespace Corpus.Collections
{
    public class Box<T>
    {
        private T value;
        public Box(T v) { value = v; }
        public T Get() { return value; }
        public void Set(T v) { value = v; }
    }

    public class Item
    {
        public string Name { get; set; }
        public int Qty { get; set; }
        public Item(string name, int qty) { Name = name; Qty = qty; }
        public override string ToString() { return Name + "x" + Qty; }
    }

    public static class Program
    {
        public static void Main()
        {
            List<int> nums = new List<int>();
            for (int i = 1; i <= 6; i++) nums.Add(i * i);
            nums.Insert(1, 100);
            nums.RemoveAt(0);
            int sum = 0;
            foreach (int n in nums) sum += n;
            Console.WriteLine(sum + " " + nums.Count + " " + nums[2] + " " + nums.Contains(25) + " " + nums.IndexOf(36));
            nums[0] = -1;
            Console.WriteLine(nums[0]);
            List<Item> items = new List<Item>();
            items.Add(new Item("bolt", 40));
            items.Add(new Item("nut", 15));
            foreach (Item it in items) Console.WriteLine(it);
            items[1].Qty += 5;
            Console.WriteLine(items[1].Qty);
            List<List<int>> rows = new List<List<int>>();
            for (int r = 0; r < 3; r++)
            {
                rows.Add(new List<int>());
                for (int c = 0; c <= r; c++) rows[r].Add(r + c);
            }
            Console.WriteLine(rows[2].Count + rows[2][2]);
            Box<string> box = new Box<string>("first");
            box.Set(box.Get() + "-second");
            Console.WriteLine(box.Get());
            Box<int> counter = new Box<int>(41);
            counter.Set(counter.Get() + 1);
            Console.WriteLine(counter.Get());
            nums.Clear();
            Console.WriteLine(nums.Count);
        }
    }
}
