// translate/rules/java_csharp_tables.cpp -- the tables of the Java to C# rule set (the library classes, their generics and delegates) and the small questions about a node or a type.
#include "translate/rules/java_csharp_pass.hpp"

namespace cb::translate::rules::java_csharp {

namespace jcs {

Node* strip(Node* e) {
    while (const auto* p = ir::get<ir::Paren>(e)) e = p->x;
    return e;
}

const std::string* qual(const TypeP& t) {
    const auto* c = t ? std::get_if<ir::ClassType>(&t->body) : nullptr;
    return c != nullptr ? &c->name : nullptr;
}

bool string_lit(Node* e) {
    const auto* l = ir::get<ir::Lit>(e);
    return l != nullptr && std::holds_alternative<std::string>(l->value);
}
bool null_lit(Node* e) {
    const auto* l = ir::get<ir::Lit>(e);
    return l != nullptr && std::holds_alternative<std::monostate>(l->value);
}
bool is_java_string(const TypeP& t) {
    const std::string* q = qual(t);
    return q != nullptr && *q == "java.lang.String";
}
bool integral(const TypeP& t) {
    if (!t) return false;
    const std::string_view k = t->kind();
    return k == "i8" || k == "i16" || k == "i32" || k == "i64" || k == "u16";
}

std::vector<Node*> body_statements(const ir::Suite& body) {
    if (const auto* one = std::get_if<Node*>(&body)) {
        if (const ir::Block* b = ir::get<ir::Block>(*one)) return b->stmts;
    }
    return ir::statements(body);
}

// The nodes of a member, leaving out the bodies of classes declared inside it.
std::vector<Node*> own_nodes(Node* root) {
    std::vector<Node*> out;
    std::vector<Node*> todo{root};
    while (!todo.empty()) {
        Node* n = todo.back();
        todo.pop_back();
        if (n == nullptr || ir::is<ir::ClassDecl>(n) || ir::is<ir::LocalClass>(n)) continue;
        out.push_back(n);
        if (const auto* made = ir::get<ir::New>(n); made != nullptr && made->body != nullptr) {
            todo.insert(todo.end(), made->args.begin(), made->args.end());
            if (made->outer != nullptr) todo.push_back(made->outer);
            continue;
        }
        for (Node* child : ir::children(*n)) todo.push_back(child);
    }
    return out;
}

// ---- the tables -----------------------------------------------------------------------------------------------------------------

const TypeP& char_type() {
    static const TypeP t = ir::prim_type(ir::Prim::U16, std::nullopt, ir::CharEncoding::Utf16);
    return t;
}

// a box -> the number it holds
std::optional<ir::Prim> box_prim(std::string_view q) {
    static const std::unordered_map<std::string_view, ir::Prim> m = {
        {"java.lang.Integer", ir::Prim::I32}, {"java.lang.Long", ir::Prim::I64}, {"java.lang.Short", ir::Prim::I16}, {"java.lang.Byte", ir::Prim::I8},
        {"java.lang.Character", ir::Prim::U16}, {"java.lang.Boolean", ir::Prim::Bool}, {"java.lang.Double", ir::Prim::F64}, {"java.lang.Float", ir::Prim::F32}};
    const auto it = m.find(q);
    if (it == m.end()) return std::nullopt;
    return it->second;
}
bool is_box(const TypeP& t) {
    const std::string* q = qual(t);
    return q != nullptr && box_prim(*q).has_value();
}

// Java class -> the .NET class that stands for it (a name with no namespace is the runtime's)
const std::unordered_map<std::string_view, std::string_view>& class_table() {
    static const std::unordered_map<std::string_view, std::string_view> m = {
        {"java.lang.String", "System.String"}, {"java.lang.Object", "System.Object"}, {"java.lang.Number", "System.Object"},
        {"java.lang.CharSequence", "System.String"}, {"java.lang.StringBuilder", "System.Text.StringBuilder"},
        {"java.lang.StringBuffer", "System.Text.StringBuilder"}, {"java.lang.Math", "System.Math"}, {"java.lang.StrictMath", "System.Math"},
        {"java.lang.System", "System.Console"}, {"java.lang.Throwable", "System.Exception"}, {"java.lang.Exception", "System.Exception"},
        {"java.lang.RuntimeException", "System.Exception"}, {"java.lang.Error", "System.Exception"}, {"java.lang.OutOfMemoryError", "System.OutOfMemoryException"},
        {"java.lang.ArithmeticException", "System.ArithmeticException"}, {"java.lang.NullPointerException", "System.NullReferenceException"},
        {"java.lang.ArrayIndexOutOfBoundsException", "System.IndexOutOfRangeException"},
        {"java.lang.IndexOutOfBoundsException", "System.ArgumentOutOfRangeException"},
        {"java.lang.StringIndexOutOfBoundsException", "System.ArgumentOutOfRangeException"},
        {"java.lang.IllegalArgumentException", "System.ArgumentException"}, {"java.lang.IllegalStateException", "System.InvalidOperationException"},
        {"java.lang.UnsupportedOperationException", "System.NotSupportedException"}, {"java.lang.NumberFormatException", "System.FormatException"},
        {"java.lang.ClassCastException", "System.InvalidCastException"}, {"java.lang.NegativeArraySizeException", "System.OverflowException"},
        {"java.util.NoSuchElementException", "System.InvalidOperationException"}, {"java.lang.Comparable", "System.IComparable"},
        {"java.lang.Iterable", "System.Collections.Generic.IEnumerable"}, {"java.lang.AutoCloseable", "System.IDisposable"},
        {"java.io.Closeable", "System.IDisposable"}, {"java.io.IOException", "System.IO.IOException"}, {"java.lang.Runnable", "System.Action"},
        {"java.util.Random", "JavaRandom"}};
    return m;
}

// Java generic collection -> the .NET generic, its arity
const std::unordered_map<std::string_view, std::pair<std::string_view, std::size_t>>& generic_table() {
    static const std::unordered_map<std::string_view, std::pair<std::string_view, std::size_t>> m = {
        {"java.util.List", {"System.Collections.Generic.List", 1}}, {"java.util.ArrayList", {"System.Collections.Generic.List", 1}},
        {"java.util.LinkedList", {"System.Collections.Generic.List", 1}}, {"java.util.Vector", {"System.Collections.Generic.List", 1}},
        {"java.util.Collection", {"System.Collections.Generic.ICollection", 1}}, {"java.util.AbstractList", {"System.Collections.Generic.List", 1}},
        {"java.util.Map", {"System.Collections.Generic.IDictionary", 2}}, {"java.util.HashMap", {"JHashMap", 2}},
        {"java.util.LinkedHashMap", {"JLinkedHashMap", 2}}, {"java.util.Hashtable", {"System.Collections.Generic.Dictionary", 2}},
        {"java.util.TreeMap", {"System.Collections.Generic.SortedDictionary", 2}}, {"java.util.SortedMap", {"System.Collections.Generic.IDictionary", 2}},
        {"java.util.Set", {"System.Collections.Generic.ISet", 1}}, {"java.util.HashSet", {"JHashSet", 1}}, {"java.util.LinkedHashSet", {"JLinkedHashSet", 1}},
        {"java.util.TreeSet", {"System.Collections.Generic.SortedSet", 1}}, {"java.util.SortedSet", {"System.Collections.Generic.ISet", 1}},
        {"java.util.Map.Entry", {"System.Collections.Generic.KeyValuePair", 2}}, {"java.util.Iterator", {"JIterator", 1}}};
    return m;
}


const TypeP& obj_type() {
    static const TypeP t = ir::class_type("java.lang.Object");
    return t;
}
const std::unordered_map<std::string_view, Delegate>& function_table() {
    static const auto same = [](TArgs a) { return a; };
    static const auto with_bool = [](TArgs a) { a.push_back(ir::bool_type()); return a; };
    static const std::unordered_map<std::string_view, Delegate> m = {
        {"java.util.function.Function", {"System.Func", same}}, {"java.util.function.BiFunction", {"System.Func", same}},
        {"java.util.function.Supplier", {"System.Func", same}}, {"java.util.function.Consumer", {"System.Action", same}},
        {"java.util.function.BiConsumer", {"System.Action", same}}, {"java.util.function.Predicate", {"System.Func", with_bool}},
        {"java.util.function.BiPredicate", {"System.Func", with_bool}},
        {"java.util.function.UnaryOperator", {"System.Func", [](TArgs a) { const TypeP t = a.empty() ? obj_type() : a[0]; return TArgs{t, t}; }}},
        {"java.util.function.BinaryOperator", {"System.Func", [](TArgs a) { const TypeP t = a.empty() ? obj_type() : a[0]; return TArgs{t, t, t}; }}},
        {"java.util.function.IntBinaryOperator", {"System.Func", [](TArgs) { return TArgs{ir::i32_type(), ir::i32_type(), ir::i32_type()}; }}},
        {"java.util.function.IntUnaryOperator", {"System.Func", [](TArgs) { return TArgs{ir::i32_type(), ir::i32_type()}; }}},
        {"java.util.function.IntPredicate", {"System.Func", [](TArgs) { return TArgs{ir::i32_type(), ir::bool_type()}; }}},
        {"java.util.function.IntFunction", {"System.Func", [](TArgs a) { a.insert(a.begin(), ir::i32_type()); return a; }}},
        {"java.util.function.IntConsumer", {"System.Action", [](TArgs) { return TArgs{ir::i32_type()}; }}},
        {"java.util.function.ToIntFunction", {"System.Func", [](TArgs a) { a.push_back(ir::i32_type()); return a; }}},
        {"java.util.function.IntSupplier", {"System.Func", [](TArgs) { return TArgs{ir::i32_type()}; }}},
        {"java.util.function.DoubleUnaryOperator", {"System.Func", [](TArgs) { const TypeP d = ir::prim_type(ir::Prim::F64); return TArgs{d, d}; }}},
        {"java.util.Comparator", {"System.Comparison", same}}};
    return m;
}

// The functional interfaces' one method: its name and arity.
std::optional<std::pair<std::string_view, std::size_t>> functional_method(std::string_view q) {
    static const std::unordered_map<std::string_view, std::pair<std::string_view, std::size_t>> m = {
        {"java.util.function.Function", {"apply", 1}}, {"java.util.function.BiFunction", {"apply", 2}}, {"java.util.function.Supplier", {"get", 0}},
        {"java.util.function.Consumer", {"accept", 1}}, {"java.util.function.BiConsumer", {"accept", 2}}, {"java.util.function.Predicate", {"test", 1}},
        {"java.util.function.BiPredicate", {"test", 2}}, {"java.util.function.UnaryOperator", {"apply", 1}}, {"java.util.function.BinaryOperator", {"apply", 2}},
        {"java.util.function.IntBinaryOperator", {"applyAsInt", 2}}, {"java.util.function.IntUnaryOperator", {"applyAsInt", 1}},
        {"java.util.function.IntPredicate", {"test", 1}}, {"java.util.function.IntFunction", {"apply", 1}}, {"java.util.function.IntConsumer", {"accept", 1}},
        {"java.util.function.ToIntFunction", {"applyAsInt", 1}}, {"java.util.function.IntSupplier", {"getAsInt", 0}},
        {"java.util.function.DoubleUnaryOperator", {"applyAsDouble", 1}}, {"java.util.Comparator", {"compare", 2}}, {"java.lang.Runnable", {"run", 0}}};
    const auto it = m.find(q);
    if (it == m.end()) return std::nullopt;
    return it->second;
}

// A library class's family: the classes that answer a call the same way (the registry's keys use the family).
const std::unordered_map<std::string, std::string>& family_table() {
    static const std::unordered_map<std::string, std::string> m = [] {
        std::unordered_map<std::string, std::string> t = {
            {"java.lang.String", "String"}, {"java.lang.StringBuilder", "StringBuilder"}, {"java.lang.StringBuffer", "StringBuilder"},
            {"java.lang.AbstractStringBuilder", "StringBuilder"}, {"java.lang.Object", "Object"}, {"java.lang.Math", "Math"},
            {"java.lang.StrictMath", "Math"}, {"java.lang.Integer", "Integer"}, {"java.lang.Long", "Long"}, {"java.lang.Double", "Double"},
            {"java.lang.Float", "Float"}, {"java.lang.Boolean", "Boolean"}, {"java.lang.Character", "Character"}, {"java.lang.Byte", "Byte"},
            {"java.lang.Short", "Short"}, {"java.lang.System", "System"}, {"java.lang.Thread", "Thread"}, {"java.io.PrintStream", "PrintStream"},
            {"java.util.Arrays", "Arrays"}, {"java.util.Collections", "Collections"}, {"java.util.Random", "Random"},
            {"java.lang.Throwable", "Throwable"}, {"java.lang.Exception", "Throwable"}, {"java.lang.RuntimeException", "Throwable"},
            {"java.util.Map.Entry", "Entry"}, {"java.lang.Number", "Integer"}, {"java.lang.CharSequence", "String"}, {"java.lang.Enum", "Enum"}};
        for (const char* n : {"List", "ArrayList", "LinkedList", "Vector", "Collection", "AbstractList", "AbstractCollection", "Iterable", "AbstractSequentialList"})
            t[std::string("java.util.") + n] = "List";
        t["java.lang.Iterable"] = "List";
        for (const char* n : {"Map", "HashMap", "LinkedHashMap", "TreeMap", "AbstractMap", "SortedMap", "Hashtable", "NavigableMap"}) t[std::string("java.util.") + n] = "Map";
        for (const char* n : {"Set", "HashSet", "LinkedHashSet", "TreeSet", "AbstractSet", "SortedSet", "NavigableSet"}) t[std::string("java.util.") + n] = "Set";
        for (const auto& [q, d] : function_table()) t[std::string(q)] = std::string(q.substr(q.rfind('.') + 1));
        t["java.lang.Runnable"] = "Runnable";
        return t;
    }();
    return m;
}

// The methods every exception has from Throwable.
bool throwable_method(std::string_view name) {
    static const std::unordered_set<std::string_view> names = {"getMessage", "getLocalizedMessage", "getCause", "printStackTrace", "getSuppressed",
                                                               "addSuppressed", "getStackTrace", "initCause", "fillInStackTrace"};
    return names.contains(name);
}

std::optional<std::string_view> object_method(std::string_view name, std::size_t arity) {
    if (name == "toString" && arity == 0) return "ToString";
    if (name == "equals" && arity == 1) return "Equals";
    if (name == "hashCode" && arity == 0) return "GetHashCode";
    return std::nullopt;
}

std::string param_key(const TypeP& p) {
    const std::string_view kind = p->kind();
    if (kind == "typevar") return "Object";
    static const std::unordered_map<std::string_view, std::string_view> by_kind = {
        {"i32", "int"}, {"i64", "long"}, {"i16", "int"}, {"i8", "int"}, {"u16", "int"}, {"f32", "float"}, {"f64", "double"}, {"bool", "boolean"}};
    if (const auto it = by_kind.find(kind); it != by_kind.end()) return std::string(it->second);
    if (kind == "class") return p->simple();
    if (const auto* a = std::get_if<ir::ArrayType>(&p->body); a != nullptr && a->elem && a->elem->kind() == "u16") return "char[]";
    return "Object";
}

// a .NET short name a template names -> its namespace-qualified name (the runtime's stay as they are)
std::string dotnet_class(std::string_view name) {
    static const std::unordered_set<std::string_view> system = {"Math", "Console", "Convert", "Array", "Environment", "StringComparison", "BitConverter",
                                                                 "Enum", "Func", "Action", "Comparison", "Exception"};
    if (system.contains(name)) return "System." + std::string(name);
    if (name == "StringBuilder") return "System.Text.StringBuilder";
    if (name == "Comparer" || name == "List" || name == "Dictionary") return "System.Collections.Generic." + std::string(name);
    return std::string(name);
}


}  // namespace jcs

}  // namespace cb::translate::rules::java_csharp
