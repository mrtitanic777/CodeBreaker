// cb-unity: alone
// Tests of the Swift reader (translate/frontends/swift): what each form of the language reads as, written as text (syntax.hpp's to_text).
#include "translate/frontends/swift/parser.hpp"

#include <string>

#include "core/error.hpp"
#include "core/testing.hpp"

namespace {

namespace sw = cb::translate::frontends::swift;

std::string read(std::string_view source) {
    cb::Arena arena;
    std::string out;
    for (const sw::Stmt* s : sw::parse(arena, source, "t.swift")) out += (out.empty() ? "" : "\n") + sw::to_text(*s);
    return out;
}
std::string refused(std::string_view source) {
    try {
        return "read as " + read(source);
    } catch (const cb::ParseError& e) {
        return e.what();
    }
}
void check(std::string_view source, std::string_view expected) { CB_CHECK_EQ(read(source), std::string(expected)); }
void refuse(std::string_view source, std::string_view reason) {
    const std::string why = refused(source);
    if (why.find(reason) == std::string::npos) cb::testing::record_failure(__FILE__, __LINE__, std::string(source) + ": expected a refusal with '" + std::string(reason) + "', got: " + why);
}

}  // namespace

CB_TEST("translate.swift_parser.operators_group_as_swift_groups_them", [] {
    check("a + b * c", "(+ a (* b c))");
    check("a - b - c", "(- (- a b) c)");
    check("a + b & c", "(+ a (& b c))");                 // (C would add first)
    check("a ^ b &+ c", "(&+ (^ a b) c)");
    check("a + b << c", "(+ a (<< b c))");
    check("a & b == c", "(== (& a b) c)");
    check("a < b && c >= d || e", "(|| (&& (< a b) (>= c d)) e)");
    check("a ?? b ?? c", "(?? a (?? b c))");
    check("a ?? b == c", "(== (?? a b) c)");
    check("x is T && y", "(&& (is x T) y)");
    check("x as! T == y", "(== (as! x T) y)");
    check("a ? b : c ? d : e", "(?: a b (?: c d e))");
    check("a = b ? c : d", "(= a (?: b c d))");
    check("a &+= b &* c", "(&+= a (&* b c))");
    check("0..<n + 1", "(..< 0 (+ n 1))");
    check("try! f() + 1", "(try! (+ (call f) 1))");
    refuse("a < b < c", "do not group");
    refuse("a << b << c", "do not group");
    refuse("a +b", "a space on one side only");
    refuse("a <> b", "is not declared");
    refuse("!!a", "a value expected");
});

CB_TEST("translate.swift_parser.spaces_tell_prefix_binary_and_postfix_apart", [] {
    check("-x - -1", "(- (prefix - x) (prefix - 1))");
    check("!a.b!", "(prefix ! a.b!)");
    check("a-b", "(- a b)");
    check("a?.b!.c?[0]", "(at a?.b!.c? 0)");
    check("d[i...]", "(at d (postfix ... i))");
    check("d[..<i]", "(at d (prefix ..< i))");
    check("f(&x, !y)", "(call f (inout x) (prefix ! y))");
    check("a\n-b", "a\n(prefix - b)");
    check("a\n  + b", "(+ a b)");
    check("a\n  .b()\n  .c", "(call a.b).c");
    check("f\n(x)", "f\n(tuple x)");
    check("a; b", "a\nb");
});

CB_TEST("translate.swift_parser.literals", [] {
    check("0x1F_f", "511");
    check("0b101", "5");
    check("0o17", "15");
    check("18446744073709551615", "18446744073709551615");
    check("1_000.5e-1", "100.05");
    check("0x1p3", "8.");
    check("t.0.1", "t.0.1");
    check("5.max", "5.max");
    check(R"~("a\n\"\u{41}")~", R"~("a\x0a\"A")~");
    check(R"~("")~", R"~("")~");
    check(R"~("x\(a + f("y)"))z\(b)")~", R"~((text "x" (+ a (call f "y)")) "z" b))~");
    check(R"~(#"a\n\#(b)"#)~", R"~((text "a\\n" b))~");
    check("\"\"\"\n    a\n      b \"q\"\n\n    c\n    \"\"\"", R"~("a\x0a  b \"q\"\x0a\x0ac")~");
    check("[1, 2,]", "[1, 2]");
    check("[:]", "[:]");
    check("[a: 1, b: 2]", "[a: 1, b: 2]");
    refuse("18446744073709551616", "out of range");
    refuse("\"abc", "not closed");
    refuse("\"\\q\"", "an escape Swift does not have");
    refuse("/* /* */", "a comment is not closed");
    check("a /* b /* c */ */ + d // e", "(+ a d)");
});

CB_TEST("translate.swift_parser.calls_types_and_closures", [] {
    check("Box<[Int?]>(a: 1)", "(call Box<[Int?]> a: 1)");
    check("Box<Box<Int>>()", "(call Box<Box<Int>>)");
    check("a < b", "(< a b)");
    check("f(a < b, c > (d))", "(call f (< a b) (> c (tuple d)))");   // (a comparison: `c > (d)` has its spaces)
    check("[T](repeating: 0, count: n)", "(call [T] repeating: 0 count: n)");
    check("x as [Box<T>?]", "(as x [Box<T>?])");
    check("v.first(where: { $0 == e })", "(call v.first where: (closure {(== $0 e)}))");
    check("v.map { $0 + 1 }", "(call v.map (closure {(+ $0 1)}))");
    check("v.reduce(0, +)", "(call v.reduce 0 (closure {(+ $0 $1)}))");
    check("f(1) { x in x } done: { }", "(call f 1 (closure (x) {x}) done: (closure {}))");
    check("{ (a: Int32, b: Int32) -> Int32 in return a &+ b }", "(closure (a: Int32, b: Int32) -> Int32 {(return (&+ a b))})");
    check("{ [weak self, n = 2] in self?.go(n) }", "(closure [weak self] [n = 2] () {(call self?.go n)})");
    check("var f: (Int, _ b: String) throws -> [String: Int]? = nil", "(var f: ((Int, b: String) throws -> [String: Int]?) = nil)");
    check("let g: (() -> Void)?", "(let g: (() -> Void)?)");
    check("var a: CBArray<Int32>! = nil", "(var a: CBArray<Int32>! = nil)");
});

CB_TEST("translate.swift_parser.statements_and_patterns", [] {
    check("if a { b } else if c { d } else { e }", "(if a {b} {(if c {d} {e})})");
    check("if let x = f(), let y, x > y { }", "(if (unwrap let x (call f)) (unwrap let y) (> x y) {})");
    check("if case .some(let v) = o { }", "(if (matches .some(let v) o) {})");
    check("guard let x = y else { return }", "(guard (unwrap let x y) {(return)})");
    check("while i < n { i += 1 }", "(while (< i n) {(+= i 1)})");
    check("repeat { a() } while b", "(repeat {(call a)} b)");
    check("for i in 0..<n where i % 2 == 0 { }", "(for let i (..< 0 n) where (== (% i 2) 0) {})");
    check("for case let o? in a.b { }", "(for let o? a.b {})");
    check("for (k, v) in d { }", "(for (let k, let v) d {})");
    check("outer: for _ in a { continue outer }", "outer: (for _ a {(continue outer)})");
    check("switch x {\ncase 1, 2...4: a\ncase .p(let q, _) where q > 1: b\n  fallthrough\ncase let (m, n): c\ncase is T: break\ndefault: d\n}",
          "(switch x (case 1, (... 2 4) {a}) (case .p(let q, _) where (> q 1) {b (fallthrough)}) (case (let m, let n) {c}) (case is T {(break)}) (default {d}))");
    check("do { try f() } catch E.bad(let n) { n } catch { throw error }", "(do {(try (call f))} (catch E.bad(let n) {n}) (catch {(throw error)}))");
    check("defer { a }", "(defer {a})");
    check("return\nx", "(return)\nx");
    refuse("if a { b", "not closed");
    refuse("a b", "the end of the statement expected");
    check("let y = if a { 1 } else { 2 }", "(let y = (if a {1} {2}))");
    refuse("#selector(a)", "not read yet");
});

CB_TEST("translate.swift_parser.declarations", [] {
    check("import Foundation", "(import Foundation)");
    check("public private(set) static var a = 1, b: Int", "public private(set) static (var a = 1 b: Int)");
    check("var n: Int { return 1 }", "(var n: Int (get {(return 1)}))");
    check("var n: Int { get { m } set(v) { m = v } }", "(var n: Int (get {m}) (set v {(= m v)}))");
    check("func f<T: P & Q, U>(_ a: inout T, by b: U = 2, c: Int...) throws -> (T, U)? where U: R, T.E == U { }",
          "(func f<T: P & Q, U> where U: R where T.E == U (_ a: inout T, by b: U = 2, c: Int...) throws -> (T, U)? {})");
    check("final class A: B, C { init?(x: Int) { }\n deinit { }\n override func g() { super.g() } }",
          "final (class A :B :C (init? (x: Int) {}) (deinit () {}) override (func g () {(call super.g)}))");
    check("struct V { static func == (a: V, b: V) -> Bool { true }\n subscript(i: Int) -> Int { get { i } } }",
          "(struct V static (func == (a: V, b: V) -> Bool {true}) (subscript (i: Int) -> Int (get {i})))");
    check("indirect enum E: Int { case a = 1, b\n case c(Int, of: E) }", "indirect (enum E :Int (case a=1 b) (case c(Int, of: E)))");
    check("protocol P: AnyObject { associatedtype T: Q\n var n: Int { get set }\n func f() -> T }", "(protocol P :AnyObject (associatedtype T: Q) (var n: Int (get) (set)) (func f () -> T))");
    check("extension Array where Element: P { typealias X = Int }", "(extension Array where Element: P (typealias X = Int))");
    check("@discardableResult func f() { }", "@discardableResult (func f () {})");
    check("func `class`() { `init`() }", "(func class () {(call init)})");
    refuse("struct A { f() }", "a member expected");
    check("struct A { var x, y: Double }", "(struct A (var x: Double y: Double))");
    check("struct A { @Within(0, 9) var n = 5 }",
          "(struct A private (var _n = (call Within wrappedValue: 5 0 9)) (var n = 5 (get {(return _n.wrappedValue)}) (set {(= _n.wrappedValue newValue)})))");
    refuse("@Within func f() { }", "is for a type's 'var'");
});

// Of a program the parts for a 32-bit Windows program are read, not its debug ones.
CB_TEST("translate.swift_parser.conditional_compilation", [] {
    check("#if os(Windows)\na\n#elseif os(Linux)\nb\n#else\nc\n#endif", "a");
    check("#if DEBUG && !os(macOS)\na\n#else\nb\n#endif\nd", "b\nd");
    check("#if os(Linux)\n#if true\na\n#else\nb\n#endif\n#elseif swift(>=5.5) && !(arch(arm64) || swift(>=6))\nc\n#endif", "c");
    refuse("#if DEBUG", "without its #endif");
});

CB_TEST("translate.swift_parser.operators_a_program_declares", [] {
    check("a ** b * c\ninfix operator **: Power\nprecedencegroup Power { associativity: right higherThan: MultiplicationPrecedence }", "(* (** a b) c)\ninfix (operator **)\n(operator Power)");
    check("infix operator ~>\na ~> b + c ? d : e", "infix (operator ~>)\n(?: (~> a (+ b c)) d e)");
    check("infix operator |>: Pipe\nprecedencegroup Pipe { associativity: left lowerThan: TernaryPrecedence }\na ? b : c |> d |> e", "infix (operator |>)\n(operator Pipe)\n(|> (|> (?: a b c) d) e)");
    refuse("a ** b", "not declared");
});

CB_TEST("translate.swift_parser.a_key_path_is_the_closure_that_reads_it", [] {
    check("a.map(\\.b.c)", "(call a.map (closure {$0.b.c}))");
    check("p[keyPath: k]", "(call k p)");
});

CB_TEST("translate.swift_parser.an_error_names_its_place_and_deep_nesting_is_refused", [] {
    CB_CHECK_EQ(refused("a\n  )"), std::string("t.swift:2:3: a value expected, not ')'"));
    refuse(std::string(100000, '('), "nests too deeply");
    refuse("a" + std::string(100000, '?'), "goes on too long");
    refuse("var a: T" + std::string(100000, '?'), "goes on too long");
    std::string sum = "a";
    for (int k = 0; k < 100000; ++k) sum += " + a";
    refuse(sum, "goes on too long");
});
