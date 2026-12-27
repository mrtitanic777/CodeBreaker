// config/swift/prelude.swift -- the part of Swift's standard library that CodeBreaker's Swift compiler knows, in Swift.
//
// Read before every program (translate/frontends/swift/sema.hpp). `@_prim` says what a type is made of where Swift has no word for it;
// `@_silgen_name` names a function of config/swift/runtime.c; the calls that begin with `_` and are declared nowhere are the compiler's.

// ---- protocols

protocol Sendable {}
protocol Copyable {}
protocol Encodable {}
protocol Decodable {}
protocol Codable: Encodable, Decodable {}
protocol Escapable {}
protocol BitwiseCopyable {}
protocol AnyObject {}
protocol Error {}
protocol LocalizedError: Error {
    var errorDescription: String? { get }
}
extension LocalizedError {
    var errorDescription: String? { return nil }
    var localizedDescription: String { return errorDescription ?? _describe(self) }
}
class NSError: Error {
    let domain: String
    let code: Int
    let userInfo: [String: Any]
    init(domain: String, code: Int, userInfo: [String: Any] = [:]) {
        self.domain = domain
        self.code = code
        self.userInfo = userInfo
    }
}
protocol CustomStringConvertible {
    var description: String { get }
}
protocol LosslessStringConvertible: CustomStringConvertible {}
protocol CustomDebugStringConvertible {
    var debugDescription: String { get }
}
protocol TextOutputStream {
    mutating func write(_ string: String)
}
protocol Equatable {
    static func == (a: Self, b: Self) -> Bool
}
protocol Hashable: Equatable {
    func hash(into hasher: inout Hasher)
}
extension Hashable {
    func hash(into hasher: inout Hasher) { hasher._mix(_hashOf(self)) }
    var hashValue: Int { return _hashOf(self) }
}
protocol Identifiable {
    associatedtype ID: Hashable
    var id: ID { get }
}
protocol Comparable: Equatable {
    static func < (a: Self, b: Self) -> Bool
}
extension Comparable {
    func clamped(to limits: ClosedRange<Self>) -> Self {
        return self < limits.lowerBound ? limits.lowerBound : limits.upperBound < self ? limits.upperBound : self
    }
}
protocol RawRepresentable {
    associatedtype RawValue
    var rawValue: RawValue { get }
}
protocol OptionSet: Equatable, RawRepresentable, ExpressibleByArrayLiteral {}
extension OptionSet {
    static func _of(_ list: [Self]) -> Self {
        var bits: Self.RawValue = 0
        for x in list { bits = bits | x.rawValue }
        return Self(rawValue: bits)
    }
    var isEmpty: Bool { return rawValue == 0 }
    func contains(_ member: Self) -> Bool { return rawValue & member.rawValue == member.rawValue }
    func union(_ other: Self) -> Self { return Self(rawValue: rawValue | other.rawValue) }
    func intersection(_ other: Self) -> Self { return Self(rawValue: rawValue & other.rawValue) }
    func symmetricDifference(_ other: Self) -> Self { return Self(rawValue: rawValue ^ other.rawValue) }
    func subtracting(_ other: Self) -> Self { return Self(rawValue: rawValue & ~other.rawValue) }
    func isSubset(of other: Self) -> Bool { return other.contains(self) }
    func isSuperset(of other: Self) -> Bool { return contains(other) }
    func isDisjoint(with other: Self) -> Bool { return rawValue & other.rawValue == 0 }
    mutating func formUnion(_ other: Self) { self = union(other) }
    mutating func formIntersection(_ other: Self) { self = intersection(other) }
    mutating func subtract(_ other: Self) { self = subtracting(other) }
    @discardableResult mutating func insert(_ member: Self) -> (inserted: Bool, memberAfterInsert: Self) {
        let had = contains(member)
        self = union(member)
        return (inserted: !had, memberAfterInsert: member)
    }
    @discardableResult mutating func remove(_ member: Self) -> Self? {
        let had = intersection(member)
        self = subtracting(member)
        return had.isEmpty ? nil : had
    }
}
protocol CaseIterable {}
extension CaseIterable {
    static var allCases: [Self] { return _allCases<Self>() }
}
protocol ExpressibleByIntegerLiteral {}
protocol ExpressibleByFloatLiteral {}
protocol ExpressibleByStringLiteral {}
protocol ExpressibleByArrayLiteral {}
protocol ExpressibleByDictionaryLiteral {}
protocol ExpressibleByBooleanLiteral {}
protocol ExpressibleByNilLiteral {}

struct Hasher {
    var _state: Int = 0x1505
    init() {}
    mutating func _mix(_ value: Int) {
        var h = UInt(truncatingIfNeeded: _state ^ value)
        h = (h ^ (h >> 30)) &* 0xbf58476d1ce4e5b9
        h = (h ^ (h >> 27)) &* 0x94d049bb133111eb
        _state = Int(truncatingIfNeeded: h ^ (h >> 31))
    }
    mutating func combine<H: Hashable>(_ value: H) { _mix(_hashOf(value)) }
    func finalize() -> Int { return _state }
}

// ---- numbers

protocol AdditiveArithmetic: Equatable {}
extension AdditiveArithmetic {
    static var zero: Self { return 0 }
}
protocol Numeric: AdditiveArithmetic, ExpressibleByIntegerLiteral {}
protocol SignedNumeric: Numeric {}
extension SignedNumeric {
    mutating func negate() { self = -self }
}
protocol Strideable: Comparable {}
protocol CVarArg {
    var _formatted: _FormatValue { get }
}
enum _FormatValue {
    case integer(Int, Int)
    case float(Double)
    case text(String)
}
protocol BinaryInteger: Numeric, Hashable, Strideable, LosslessStringConvertible, CVarArg {}
protocol FixedWidthInteger: BinaryInteger {}
protocol SignedInteger: BinaryInteger, SignedNumeric {}
protocol UnsignedInteger: BinaryInteger {}
protocol FloatingPoint: SignedNumeric, Hashable, Strideable {}
protocol BinaryFloatingPoint: FloatingPoint, ExpressibleByFloatLiteral {}

@_prim("bool") struct Bool: Hashable, LosslessStringConvertible, ExpressibleByBooleanLiteral, Sendable {
    init() { self = false }
    init?(_ text: String) {
        if text == "true" { self = true } else if text == "false" { self = false } else { return nil }
    }
    mutating func toggle() { self = !self }
    static func random() -> Bool { return _random() & 1 == 1 }
    var description: String { return _describe(self) }
}
@_prim("i64") struct Int: FixedWidthInteger, SignedInteger, Sendable { typealias Magnitude = UInt }
@_prim("i8") struct Int8: FixedWidthInteger, SignedInteger, Sendable { typealias Magnitude = UInt8 }
@_prim("i16") struct Int16: FixedWidthInteger, SignedInteger, Sendable { typealias Magnitude = UInt16 }
@_prim("i32") struct Int32: FixedWidthInteger, SignedInteger, Sendable { typealias Magnitude = UInt32 }
@_prim("i64") struct Int64: FixedWidthInteger, SignedInteger, Sendable { typealias Magnitude = UInt64 }
@_prim("u64") struct UInt: FixedWidthInteger, UnsignedInteger, Sendable { typealias Magnitude = UInt }
@_prim("u8") struct UInt8: FixedWidthInteger, UnsignedInteger, Sendable {
    typealias Magnitude = UInt8
    init(ascii scalar: Unicode.Scalar) { self = UInt8(scalar.value) }
}
@_prim("u16") struct UInt16: FixedWidthInteger, UnsignedInteger, Sendable { typealias Magnitude = UInt16 }
@_prim("u32") struct UInt32: FixedWidthInteger, UnsignedInteger, Sendable {
    typealias Magnitude = UInt32
    init(_ scalar: Unicode.Scalar) { self = scalar.value }
}
@_prim("u64") struct UInt64: FixedWidthInteger, UnsignedInteger, Sendable { typealias Magnitude = UInt64 }
@_prim("f64") struct Double: BinaryFloatingPoint, LosslessStringConvertible, CVarArg, Sendable {
    init?(_ text: String) {
        if !_isNumber(text) { return nil }
        self = _parseDouble(text)
    }
    init?(_ text: Substring) { self.init(String(text)) }
    var bitPattern: UInt64 { return _doubleBits(self) }
    init(bitPattern: UInt64) { self = _doubleOfBits(bitPattern) }
}
@_prim("f32") struct Float: BinaryFloatingPoint, LosslessStringConvertible, CVarArg, Sendable {
    init?(_ text: String) {
        if !_isNumber(text) { return nil }
        self = Float(_parseDouble(text))
    }
    init?(_ text: Substring) { self.init(String(text)) }
    var bitPattern: UInt32 { return _floatBits(self) }
    init(bitPattern: UInt32) { self = _floatOfBits(bitPattern) }
}
typealias CGFloat = Double
typealias Float64 = Double
typealias Float32 = Float
typealias TimeInterval = Double
@_prim("never") enum Never: Error {}

extension FixedWidthInteger {
    static var max: Self { return _maxOf<Self>() }
    static var min: Self { return _minOf<Self>() }
    static var bitWidth: Int { return _bitWidth<Self>() }
    static var isSigned: Bool { return _minOf<Self>() != 0 }
    var bitWidth: Int { return _bitWidth<Self>() }

    init?(_ text: String) { self.init(text, radix: 10) }
    init?(_ text: Substring) { self.init(String(text), radix: 10) }
    init?(_ text: Substring, radix: Int) { self.init(String(text), radix: radix) }
    init?(_ text: String, radix: Int) {
        var value: Self = 0
        var negative = false
        var digits = 0
        var at = 0
        let end = _stringSize(text)
        if at < end {
            let c = _stringByte(text, 0)
            if c == 45 || c == 43 {
                negative = c == 45
                at = 1
            }
        }
        while at < end {
            let c = Int(_stringByte(text, at))
            let d = c >= 48 && c <= 57 ? c - 48 : c >= 97 && c <= 122 ? c - 87 : c >= 65 && c <= 90 ? c - 55 : 99
            if d >= radix { return nil }
            let (scaled, over) = value.multipliedReportingOverflow(by: Self(truncatingIfNeeded: radix))
            if over { return nil }
            let digit = Self(truncatingIfNeeded: d)
            let (next, past) = negative ? scaled.subtractingReportingOverflow(digit) : scaled.addingReportingOverflow(digit)
            if past { return nil }
            value = next
            digits += 1
            at += 1
        }
        if digits == 0 { return nil }
        self = value
    }
    func addingReportingOverflow(_ other: Self) -> (partialValue: Self, overflow: Bool) {
        let r = self &+ other
        return (r, other >= 0 ? r < self : r > self)
    }
    func subtractingReportingOverflow(_ other: Self) -> (partialValue: Self, overflow: Bool) {
        let r = self &- other
        return (r, other >= 0 ? r > self : r < self)
    }
    func multipliedReportingOverflow(by other: Self) -> (partialValue: Self, overflow: Bool) {
        let r = self &* other
        if self == 0 || other == 0 { return (r, false) }
        if Self.isSigned && (self &+ 1 == 0 || other &+ 1 == 0) {
            let one = self &+ 1 == 0 ? other : self
            return (r, one == Self.min)
        }
        return (r, r / other != self)
    }
    func dividedReportingOverflow(by other: Self) -> (partialValue: Self, overflow: Bool) {
        if other == 0 || (Self.isSigned && self == Self.min && other &+ 1 == 0) { return (self, true) }
        return (self / other, false)
    }
    var nonzeroBitCount: Int {
        var n = 0
        for i in 0..<Self.bitWidth { if (self &>> Self(truncatingIfNeeded: i)) & 1 != 0 { n += 1 } }
        return n
    }
    var leadingZeroBitCount: Int {
        var n = 0
        while n < Self.bitWidth && (self &>> Self(truncatingIfNeeded: Self.bitWidth - 1 - n)) & 1 == 0 { n += 1 }
        return n
    }
    var trailingZeroBitCount: Int {
        var n = 0
        while n < Self.bitWidth && (self &>> Self(truncatingIfNeeded: n)) & 1 == 0 { n += 1 }
        return n
    }
    var byteSwapped: Self {
        var from = self
        var to: Self = 0
        for _ in 0..<(Self.bitWidth / 8) {
            to = (to &<< 8) | (from & Self(truncatingIfNeeded: 255))
            from = from &>> 8
        }
        return to
    }
    init(clamping value: Int) {
        if Self.isSigned {
            self = value < Int(Self.min) ? Self.min : value > Int(Self.max) ? Self.max : Self(truncatingIfNeeded: value)
        } else {
            self = value < 0 ? 0 : UInt(value) > UInt(Self.max) ? Self.max : Self(truncatingIfNeeded: value)
        }
    }
    static func random(in range: Range<Self>) -> Self {
        if range.isEmpty { fatalError("Can't get random value with an empty range") }
        let width = UInt64(truncatingIfNeeded: range.upperBound) &- UInt64(truncatingIfNeeded: range.lowerBound)
        return range.lowerBound &+ Self(truncatingIfNeeded: _random() % width)
    }
    static func random(in range: ClosedRange<Self>) -> Self {
        let width = UInt64(truncatingIfNeeded: range.upperBound) &- UInt64(truncatingIfNeeded: range.lowerBound) &+ 1
        return range.lowerBound &+ Self(truncatingIfNeeded: width == 0 ? _random() : _random() % width)
    }
}
extension BinaryInteger {
    var description: String { return _describe(self) }
    var _formatted: _FormatValue { return .integer(Int(truncatingIfNeeded: self), _bitWidth<Self>()) }
    var magnitude: Magnitude { return self < 0 ? 0 &- Magnitude(truncatingIfNeeded: self) : Magnitude(truncatingIfNeeded: self) }
    func signum() -> Self { return self > 0 ? 1 : self == 0 ? 0 : Self(truncatingIfNeeded: -1) }
    func isMultiple(of other: Self) -> Bool { return other == 0 ? self == 0 : self % other == 0 }
    func quotientAndRemainder(dividingBy other: Self) -> (quotient: Self, remainder: Self) { return (self / other, self % other) }
    func advanced(by n: Int) -> Self { return Self(Int(self) + n) }
    func distance(to other: Self) -> Int { return Int(other) - Int(self) }
    init?(exactly value: Int) {
        let r = Self(truncatingIfNeeded: value)
        if Int(truncatingIfNeeded: r) != value || (r < 0) != (value < 0) { return nil }
        self = r
    }
    init?(exactly value: Double) {
        if value != value.rounded(.towardZero) || value.magnitude > 9.2e18 { return nil }
        self.init(exactly: Int(value))
    }
}
enum FloatingPointSign: Int {
    case plus, minus
}
enum FloatingPointRoundingRule {
    case toNearestOrAwayFromZero, toNearestOrEven, up, down, towardZero, awayFromZero
}
extension BinaryFloatingPoint {
    static var infinity: Self { return Self(_doubleOfBits(0x7ff0000000000000)) }
    static var nan: Self { return Self(_doubleOfBits(0x7ff8000000000000)) }
    static var pi: Self { return 3.141592653589793 }
    static var greatestFiniteMagnitude: Self { return _maxOf<Self>() }
    static var leastNormalMagnitude: Self { return _minOf<Self>() }
    static var ulpOfOne: Self { return _bitWidth<Self>() == 64 ? 2.220446049250313e-16 : 1.1920929e-07 }
    var description: String { return _describe(self) }
    var _formatted: _FormatValue { return .float(Double(self)) }
    var isNaN: Bool { return self != self }
    var isInfinite: Bool { return self == Self.infinity || self == -Self.infinity }
    var isFinite: Bool { return self - self == 0 }
    var isZero: Bool { return self == 0 }
    var sign: FloatingPointSign { return _doubleBits(Double(self)) >> 63 == 0 ? .plus : .minus }
    var magnitude: Self { return Self(_doubleOfBits(_doubleBits(Double(self)) & 0x7fffffffffffffff)) }
    func rounded() -> Self { return rounded(.toNearestOrAwayFromZero) }
    func rounded(_ rule: FloatingPointRoundingRule) -> Self {
        let x = Double(self)
        switch rule {
        case .up: return Self(ceil(x))
        case .down: return Self(floor(x))
        case .towardZero: return Self(trunc(x))
        case .awayFromZero: return Self(x < 0 ? floor(x) : ceil(x))
        case .toNearestOrAwayFromZero: return Self(_roundAway(x))
        case .toNearestOrEven:
            let r = _roundAway(x)
            if fabs(x - trunc(x)) == 0.5 { return Self(2 * _roundAway(x / 2)) }
            return Self(r)
        }
    }
    mutating func round() { self = rounded() }
    mutating func round(_ rule: FloatingPointRoundingRule) { self = rounded(rule) }
    func squareRoot() -> Self { return Self(sqrt(Double(self))) }
    func truncatingRemainder(dividingBy other: Self) -> Self { return Self(fmod(Double(self), Double(other))) }
    func isLess(than other: Self) -> Bool { return self < other }
    func distance(to other: Self) -> Self { return other - self }
    func advanced(by n: Self) -> Self { return self + n }
    static func random(in range: Range<Self>) -> Self { return range.lowerBound + (range.upperBound - range.lowerBound) * Self(Double(_random() >> 11) / 9007199254740992.0) }
    static func random(in range: ClosedRange<Self>) -> Self { return range.lowerBound + (range.upperBound - range.lowerBound) * Self(Double(_random() >> 11) / 9007199254740991.0) }
}

@_silgen_name("sw_random") func _random() -> UInt64
@_silgen_name("sw_double_bits") func _doubleBits(_ x: Double) -> UInt64
@_silgen_name("sw_double_of_bits") func _doubleOfBits(_ x: UInt64) -> Double
@_silgen_name("sw_float_bits") func _floatBits(_ x: Float) -> UInt32
@_silgen_name("sw_float_of_bits") func _floatOfBits(_ x: UInt32) -> Float
@_silgen_name("sw_parse_double") func _parseDouble(_ text: String) -> Double
@_silgen_name("sw_is_number") func _isNumber(_ text: String) -> Bool
@_silgen_name("sw_sqrt") func sqrt(_ x: Double) -> Double
@_silgen_name("sw_floor") func floor(_ x: Double) -> Double
@_silgen_name("sw_ceil") func ceil(_ x: Double) -> Double
@_silgen_name("sw_trunc") func trunc(_ x: Double) -> Double
@_silgen_name("sw_sin") func sin(_ x: Double) -> Double
@_silgen_name("sw_cos") func cos(_ x: Double) -> Double
@_silgen_name("sw_tan") func tan(_ x: Double) -> Double
@_silgen_name("sw_atan2") func atan2(_ y: Double, _ x: Double) -> Double
@_silgen_name("sw_exp") func exp(_ x: Double) -> Double
@_silgen_name("sw_log") func log(_ x: Double) -> Double
@_silgen_name("sw_fmod") func fmod(_ x: Double, _ y: Double) -> Double
@_silgen_name("sw_pow") func pow(_ x: Double, _ y: Double) -> Double
func round(_ x: Double) -> Double { return _roundAway(x) }
func _roundAway(_ x: Double) -> Double {
    let t = trunc(x)
    return fabs(x - t) >= 0.5 ? (x < 0 ? t - 1 : t + 1) : t
}
func fabs(_ x: Double) -> Double { return _doubleOfBits(_doubleBits(x) & 0x7fffffffffffffff) }
func atan(_ x: Double) -> Double { return atan2(x, 1) }
func asin(_ x: Double) -> Double { return atan2(x, sqrt(1 - x * x)) }
func acos(_ x: Double) -> Double { return atan2(sqrt(1 - x * x), x) }
func log2(_ x: Double) -> Double { return log(x) / 0.6931471805599453 }
func log10(_ x: Double) -> Double { return log(x) / 2.302585092994046 }
func hypot(_ x: Double, _ y: Double) -> Double { return sqrt(x * x + y * y) }
func cbrt(_ x: Double) -> Double { return x < 0 ? -pow(-x, 1.0 / 3.0) : pow(x, 1.0 / 3.0) }

func abs<T: SignedNumeric & Comparable>(_ x: T) -> T { return x < 0 ? -x : x }
func min<T: Comparable>(_ a: T, _ b: T) -> T { return b < a ? b : a }
func max<T: Comparable>(_ a: T, _ b: T) -> T { return b < a ? a : b }
func min<T: Comparable>(_ a: T, _ b: T, _ c: T, _ rest: T...) -> T {
    var m = min(min(a, b), c)
    for x in rest { m = min(m, x) }
    return m
}
func max<T: Comparable>(_ a: T, _ b: T, _ c: T, _ rest: T...) -> T {
    var m = max(max(a, b), c)
    for x in rest { m = max(m, x) }
    return m
}

// ---- stopping

@_silgen_name("sw_fatal") func _fatal(_ kind: String, _ message: String) -> Never
@_silgen_name("sw_exit") func exit(_ code: Int32) -> Never
func fatalError(_ message: String = "") -> Never { _fatal("Fatal error", message) }
func preconditionFailure(_ message: String = "") -> Never { _fatal("Fatal error", message) }
func assertionFailure(_ message: String = "") { _fatal("Fatal error", message) }
func precondition(_ condition: Bool, _ message: @autoclosure () -> String = "") {
    if !condition { _fatal("Precondition failed", message()) }
}
func assert(_ condition: Bool, _ message: @autoclosure () -> String = "") {
    if !condition { _fatal("Assertion failed", message()) }
}

// ---- optionals

enum Optional<Wrapped> {
    case none
    case some(Wrapped)
    init(_ value: Wrapped) { self = .some(value) }
    func map<U>(_ transform: (Wrapped) throws -> U) rethrows -> U? {
        if case .some(let x) = self { return .some(try transform(x)) }
        return .none
    }
    func flatMap<U>(_ transform: (Wrapped) throws -> U?) rethrows -> U? {
        if case .some(let x) = self { return try transform(x) }
        return .none
    }
    var unsafelyUnwrapped: Wrapped { return self! }
}
extension Optional: Equatable where Wrapped: Equatable {}
extension Optional: Hashable where Wrapped: Hashable {}

enum Result<Success, Failure> {
    case success(Success)
    case failure(Failure)
    func map<U>(_ transform: (Success) -> U) -> Result<U, Failure> {
        switch self {
        case .success(let x): return .success(transform(x))
        case .failure(let e): return .failure(e)
        }
    }
    func flatMap<U>(_ transform: (Success) -> Result<U, Failure>) -> Result<U, Failure> {
        switch self {
        case .success(let x): return transform(x)
        case .failure(let e): return .failure(e)
        }
    }
    func mapError<F>(_ transform: (Failure) -> F) -> Result<Success, F> {
        switch self {
        case .success(let x): return .success(x)
        case .failure(let e): return .failure(transform(e))
        }
    }
}
extension Result where Failure == Error {
    init(catching body: () throws -> Success) {
        do { self = .success(try body()) } catch { self = .failure(error) }
    }
}
extension Result where Failure: Error {
    func get() throws -> Success {
        switch self {
        case .success(let x): return x
        case .failure(let e): throw e
        }
    }
}

// ---- sequences

protocol IteratorProtocol {
    associatedtype Element
    mutating func next() -> Element?
}
protocol Sequence {
    associatedtype Element
    associatedtype Iterator: IteratorProtocol
    func makeIterator() -> Iterator
}
extension IteratorProtocol {
    func makeIterator() -> Self { return self }
}
protocol Collection: Sequence {
    associatedtype Index
    associatedtype SubSequence
    var startIndex: Index { get }
    var endIndex: Index { get }
    func index(after i: Index) -> Index
}
protocol MutableCollection: Collection {}
protocol RangeReplaceableCollection: Collection {}
protocol BidirectionalCollection: Collection {
    func index(before i: Index) -> Index
}
protocol RandomAccessCollection: BidirectionalCollection {}

struct AnyIterator<Element>: IteratorProtocol, Sequence {
    typealias Iterator = AnyIterator<Element>
    let _next: () -> Element?
    init(_ body: @escaping () -> Element?) { _next = body }
    mutating func next() -> Element? { return _next() }
}
struct AnySequence<Element>: Sequence {
    typealias Iterator = AnyIterator<Element>
    let _make: () -> AnyIterator<Element>
    func makeIterator() -> AnyIterator<Element> { return _make() }
}
// What `.lazy` gives: each step is done only when a value is asked for.
struct LazySequence<Element>: Sequence {
    typealias Iterator = AnyIterator<Element>
    let _make: () -> AnyIterator<Element>
    func makeIterator() -> AnyIterator<Element> { return _make() }
    var lazy: LazySequence<Element> { return self }
    var first: Element? {
        var i = _make()
        return i.next()
    }
    func map<T>(_ transform: @escaping (Element) -> T) -> LazySequence<T> {
        let make = _make
        return LazySequence<T>(_make: {
            var i = make()
            return AnyIterator<T>({
                guard let x = i.next() else { return nil }
                return transform(x)
            })
        })
    }
    func compactMap<T>(_ transform: @escaping (Element) -> T?) -> LazySequence<T> {
        let make = _make
        return LazySequence<T>(_make: {
            var i = make()
            return AnyIterator<T>({
                while let x = i.next() { if let y = transform(x) { return y } }
                return nil
            })
        })
    }
    func filter(_ isIncluded: @escaping (Element) -> Bool) -> LazySequence<Element> {
        let make = _make
        return LazySequence<Element>(_make: {
            var i = make()
            return AnyIterator<Element>({
                while let x = i.next() { if isIncluded(x) { return x } }
                return nil
            })
        })
    }
    func prefix(_ n: Int) -> LazySequence<Element> {
        let make = _make
        return LazySequence<Element>(_make: {
            var i = make()
            var left = n
            return AnyIterator<Element>({
                if left <= 0 { return nil }
                left -= 1
                return i.next()
            })
        })
    }
    func prefix(while predicate: @escaping (Element) -> Bool) -> LazySequence<Element> {
        let make = _make
        return LazySequence<Element>(_make: {
            var i = make()
            var done = false
            return AnyIterator<Element>({
                if done { return nil }
                guard let x = i.next(), predicate(x) else {
                    done = true
                    return nil
                }
                return x
            })
        })
    }
    func dropFirst(_ n: Int = 1) -> LazySequence<Element> {
        let make = _make
        return LazySequence<Element>(_make: {
            var i = make()
            var left = n
            return AnyIterator<Element>({
                while left > 0 {
                    left -= 1
                    if i.next() == nil { return nil }
                }
                return i.next()
            })
        })
    }
}
struct IndexingIterator<Base: Collection>: IteratorProtocol {
    typealias Element = Base.Element
    let _base: Base
    var _at: Base.Index
    mutating func next() -> Base.Element? {
        if _at == _base.endIndex { return nil }
        let i = _at
        _at = _base.index(after: i)
        return _base[i]
    }
}
struct EnumeratedSequence<Base: Sequence>: Sequence {
    typealias Element = (offset: Int, element: Base.Element)
    struct Iterator: IteratorProtocol {
        typealias Element = (offset: Int, element: Base.Element)
        var _base: Base.Iterator
        var _at: Int = 0
        mutating func next() -> (offset: Int, element: Base.Element)? {
            guard let x = _base.next() else { return nil }
            _at += 1
            return (offset: _at - 1, element: x)
        }
    }
    let _base: Base
    func makeIterator() -> Iterator { return Iterator(_base: _base.makeIterator()) }
}
struct Zip2Sequence<A: Sequence, B: Sequence>: Sequence {
    typealias Element = (A.Element, B.Element)
    struct Iterator: IteratorProtocol {
        typealias Element = (A.Element, B.Element)
        var _a: A.Iterator
        var _b: B.Iterator
        mutating func next() -> (A.Element, B.Element)? {
            guard let x = _a.next(), let y = _b.next() else { return nil }
            return (x, y)
        }
    }
    let _a: A
    let _b: B
    func makeIterator() -> Iterator { return Iterator(_a: _a.makeIterator(), _b: _b.makeIterator()) }
}
func zip<A: Sequence, B: Sequence>(_ a: A, _ b: B) -> Zip2Sequence<A, B> { return Zip2Sequence<A, B>(_a: a, _b: b) }

struct StrideTo<Element: Strideable>: Sequence, IteratorProtocol {
    typealias Iterator = StrideTo<Element>
    var _at: Element
    let _end: Element
    let _step: Element
    let _through: Bool
    var _done: Bool = false
    mutating func next() -> Element? {
        if _done || (_step > 0 ? (_through ? _at > _end : _at >= _end) : (_through ? _at < _end : _at <= _end)) { return nil }
        let x = _at
        if _step > 0 ? _end - x < _step : x - _end < 0 - _step { _done = true } else { _at = x + _step }
        return x
    }
}
func stride<T: Strideable>(from start: T, to end: T, by step: T) -> StrideTo<T> {
    if step == 0 { fatalError("Stride size must not be zero") }
    return StrideTo<T>(_at: start, _end: end, _step: step, _through: false)
}
func stride<T: Strideable>(from start: T, through end: T, by step: T) -> StrideTo<T> {
    if step == 0 { fatalError("Stride size must not be zero") }
    return StrideTo<T>(_at: start, _end: end, _step: step, _through: true)
}
func sequence<T>(first: T, next: @escaping (T) -> T?) -> AnyIterator<T> {
    var following: T? = first
    return AnyIterator<T>({
        guard let x = following else { return nil }
        following = next(x)
        return x
    })
}
func repeatElement<T>(_ x: T, count: Int) -> [T] { return [T](repeating: x, count: count) }

extension Sequence {
    func map<T>(_ transform: (Element) throws -> T) rethrows -> [T] {
        var out = [T]()
        for x in self { out.append(try transform(x)) }
        return out
    }
    func compactMap<T>(_ transform: (Element) throws -> T?) rethrows -> [T] {
        var out = [T]()
        for x in self { if let y = try transform(x) { out.append(y) } }
        return out
    }
    func flatMap<S: Sequence>(_ transform: (Element) throws -> S) rethrows -> [S.Element] {
        var out = [S.Element]()
        for x in self { for y in try transform(x) { out.append(y) } }
        return out
    }
    func filter(_ isIncluded: (Element) throws -> Bool) rethrows -> [Element] {
        var out = [Element]()
        for x in self { if try isIncluded(x) { out.append(x) } }
        return out
    }
    func forEach(_ body: (Element) throws -> Void) rethrows { for x in self { try body(x) } }
    func reduce<R>(_ initial: R, _ next: (R, Element) throws -> R) rethrows -> R {
        var r = initial
        for x in self { r = try next(r, x) }
        return r
    }
    func reduce<R>(into initial: R, _ update: (inout R, Element) throws -> Void) rethrows -> R {
        var r = initial
        for x in self { try update(&r, x) }
        return r
    }
    func contains(where predicate: (Element) throws -> Bool) rethrows -> Bool {
        for x in self { if try predicate(x) { return true } }
        return false
    }
    func allSatisfy(_ predicate: (Element) throws -> Bool) rethrows -> Bool {
        for x in self { if !(try predicate(x)) { return false } }
        return true
    }
    func first(where predicate: (Element) throws -> Bool) rethrows -> Element? {
        for x in self { if try predicate(x) { return x } }
        return nil
    }
    func enumerated() -> EnumeratedSequence<Self> { return EnumeratedSequence<Self>(_base: self) }
    func sorted(by areInIncreasingOrder: (Element, Element) throws -> Bool) rethrows -> [Element] {
        var out = Array<Element>(self)
        try out.sort(by: areInIncreasingOrder)
        return out
    }
    func reversed() -> [Element] {
        var out = Array<Element>(self)
        out.reverse()
        return out
    }
    func shuffled() -> [Element] {
        var out = Array<Element>(self)
        out.shuffle()
        return out
    }
    func min(by areInIncreasingOrder: (Element, Element) throws -> Bool) rethrows -> Element? {
        var best: Element? = nil
        for x in self { if best == nil || (try areInIncreasingOrder(x, best!)) { best = x } }
        return best
    }
    func max(by areInIncreasingOrder: (Element, Element) throws -> Bool) rethrows -> Element? {
        var best: Element? = nil
        for x in self { if best == nil || (try areInIncreasingOrder(best!, x)) { best = x } }
        return best
    }
    func prefix(while predicate: (Element) throws -> Bool) rethrows -> [Element] {
        var out = [Element]()
        for x in self { if try predicate(x) { out.append(x) } else { break } }
        return out
    }
    func drop(while predicate: (Element) throws -> Bool) rethrows -> [Element] {
        var out = [Element]()
        var dropping = true
        for x in self {
            if dropping { if try predicate(x) { continue } else { dropping = false } }
            out.append(x)
        }
        return out
    }
    func prefix(_ n: Int) -> [Element] {
        var out = [Element]()
        if n <= 0 { return out }
        for x in self {
            out.append(x)
            if out.count == n { break }
        }
        return out
    }
    func dropFirst(_ n: Int = 1) -> [Element] {
        var out = [Element]()
        var left = n
        for x in self { if left > 0 { left -= 1 } else { out.append(x) } }
        return out
    }
    func suffix(_ n: Int) -> [Element] { return Array<Element>(Array<Element>(self).suffix(n)) }
    func dropLast(_ n: Int = 1) -> [Element] { return Array<Element>(Array<Element>(self).dropLast(n)) }
    var lazy: LazySequence<Element> {
        let all = self
        return LazySequence<Element>(_make: {
            var i = all.makeIterator()
            return AnyIterator<Element>({ return i.next() })
        })
    }
}
extension Sequence where Element: Equatable {
    func contains(_ value: Element) -> Bool {
        for x in self { if x == value { return true } }
        return false
    }
    func elementsEqual<S: Sequence>(_ other: S) -> Bool where S.Element == Element {
        let a = Array<Element>(self), b = Array<Element>(other)
        return a == b
    }
    func starts<S: Sequence>(with other: S) -> Bool where S.Element == Element {
        let a = Array<Element>(self), b = Array<Element>(other)
        if b.count > a.count { return false }
        for i in 0..<b.count { if a[i] != b[i] { return false } }
        return true
    }
    func split(separator: Element, maxSplits: Int = Int.max, omittingEmptySubsequences: Bool = true) -> [[Element]] {
        var out = [[Element]]()
        var part = [Element]()
        for x in self {
            if x == separator && out.count < maxSplits {
                if !part.isEmpty || !omittingEmptySubsequences { out.append(part) }
                part = []
            } else { part.append(x) }
        }
        if !part.isEmpty || !omittingEmptySubsequences { out.append(part) }
        return out
    }
}
extension Sequence where Element: Comparable {
    func sorted() -> [Element] {
        var out = Array<Element>(self)
        out.sort()
        return out
    }
    func min() -> Element? { return self.min(by: { $0 < $1 }) }
    func max() -> Element? { return self.max(by: { $0 < $1 }) }
}
extension Sequence where Element: AdditiveArithmetic {
    func _sum() -> Element {
        var r: Element = 0
        for x in self { r += x }
        return r
    }
}
extension Sequence where Element == String {
    func joined(separator: String = "") -> String {
        var out = ""
        var first = true
        for x in self {
            if !first { out += separator }
            first = false
            out += x
        }
        return out
    }
}
extension Sequence where Element == Substring {
    func joined(separator: String = "") -> String { return self.map({ String($0) }).joined(separator: separator) }
}
extension Sequence where Element: Sequence {
    func joined() -> [Element.Element] {
        var out = [Element.Element]()
        for x in self { for y in x { out.append(y) } }
        return out
    }
}

extension Collection {
    var isEmpty: Bool { return startIndex == endIndex }
    var count: Int {
        var n = 0
        var i = startIndex
        while i != endIndex {
            n += 1
            i = index(after: i)
        }
        return n
    }
    var first: Element? { return isEmpty ? nil : self[startIndex] }
    func index(_ i: Index, offsetBy n: Int) -> Index {
        var r = i
        var left = n
        while left > 0 {
            r = index(after: r)
            left -= 1
        }
        while left < 0 {
            r = index(before: r)
            left += 1
        }
        return r
    }
    func index(_ i: Index, offsetBy n: Int, limitedBy limit: Index) -> Index? {
        var r = i
        var left = n
        while left > 0 {
            if r == limit { return nil }
            r = index(after: r)
            left -= 1
        }
        while left < 0 {
            if r == limit { return nil }
            r = index(before: r)
            left += 1
        }
        return r
    }
    func formIndex(after i: inout Index) { i = index(after: i) }
    func distance(from a: Index, to b: Index) -> Int {
        var n = 0
        if a < b {
            var i = a
            while i != b {
                i = index(after: i)
                n += 1
            }
            return n
        }
        var i = b
        while i != a {
            i = index(after: i)
            n -= 1
        }
        return n
    }
    func firstIndex(where predicate: (Element) throws -> Bool) rethrows -> Index? {
        var i = startIndex
        while i != endIndex {
            if try predicate(self[i]) { return i }
            i = index(after: i)
        }
        return nil
    }
    func dropFirst(_ n: Int = 1) -> SubSequence { return self[(index(startIndex, offsetBy: n, limitedBy: endIndex) ?? endIndex)..<endIndex] }
    func dropLast(_ n: Int = 1) -> SubSequence {
        let left = count - n
        return self[startIndex..<index(startIndex, offsetBy: left < 0 ? 0 : left)]
    }
    func prefix(_ n: Int) -> SubSequence { return self[startIndex..<(index(startIndex, offsetBy: n, limitedBy: endIndex) ?? endIndex)] }
    func suffix(_ n: Int) -> SubSequence {
        let skip = count - n
        return self[index(startIndex, offsetBy: skip < 0 ? 0 : skip)..<endIndex]
    }
    func prefix(upTo end: Index) -> SubSequence { return self[startIndex..<end] }
    func suffix(from start: Index) -> SubSequence { return self[start..<endIndex] }
    subscript(range: PartialRangeFrom<Index>) -> SubSequence { return self[range.lowerBound..<endIndex] }
    subscript(range: PartialRangeUpTo<Index>) -> SubSequence { return self[startIndex..<range.upperBound] }
    subscript(range: PartialRangeThrough<Index>) -> SubSequence { return self[startIndex..<index(after: range.upperBound)] }
    subscript(range: ClosedRange<Index>) -> SubSequence { return self[range.lowerBound..<index(after: range.upperBound)] }
    func randomElement() -> Element? { return isEmpty ? nil : self[index(startIndex, offsetBy: Int(_random() % UInt64(count)))] }
}
extension Collection where Element: Equatable {
    func firstIndex(of value: Element) -> Index? {
        var i = startIndex
        while i != endIndex {
            if self[i] == value { return i }
            i = index(after: i)
        }
        return nil
    }
}
extension BidirectionalCollection {
    var last: Element? { return isEmpty ? nil : self[index(before: endIndex)] }
    func last(where predicate: (Element) throws -> Bool) rethrows -> Element? {
        var i = endIndex
        while i != startIndex {
            i = index(before: i)
            if try predicate(self[i]) { return self[i] }
        }
        return nil
    }
    func lastIndex(where predicate: (Element) throws -> Bool) rethrows -> Index? {
        var i = endIndex
        while i != startIndex {
            i = index(before: i)
            if try predicate(self[i]) { return i }
        }
        return nil
    }
}
extension BidirectionalCollection where Element: Equatable {
    func lastIndex(of value: Element) -> Index? {
        var i = endIndex
        while i != startIndex {
            i = index(before: i)
            if self[i] == value { return i }
        }
        return nil
    }
}

// ---- ranges

struct Range<Bound: Comparable>: Equatable {
    let lowerBound: Bound
    let upperBound: Bound
    var isEmpty: Bool { return lowerBound == upperBound }
    func contains(_ value: Bound) -> Bool { return value >= lowerBound && value < upperBound }
    func overlaps(_ other: Range<Bound>) -> Bool { return !isEmpty && !other.isEmpty && lowerBound < other.upperBound && other.lowerBound < upperBound }
    func clamped(to limits: Range<Bound>) -> Range<Bound> {
        let low = lowerBound < limits.lowerBound ? limits.lowerBound : limits.upperBound < lowerBound ? limits.upperBound : lowerBound
        let high = upperBound < limits.lowerBound ? limits.lowerBound : limits.upperBound < upperBound ? limits.upperBound : upperBound
        return low..<high
    }
    var description: String { return "\(lowerBound)..<\(upperBound)" }
}
extension Range: CustomStringConvertible {}
extension Range: Hashable where Bound: Hashable {}
extension Range: Sequence, Collection, BidirectionalCollection, RandomAccessCollection where Bound: BinaryInteger {
    typealias Element = Bound
    typealias Index = Bound
    typealias SubSequence = Range<Bound>
    typealias Iterator = _CountingIterator<Bound>
    init(_ range: ClosedRange<Bound>) { self = range.lowerBound..<(range.upperBound + 1) }
    var startIndex: Bound { return lowerBound }
    var endIndex: Bound { return upperBound }
    var count: Int { return Int(upperBound) - Int(lowerBound) }
    func index(after i: Bound) -> Bound { return i + 1 }
    func index(before i: Bound) -> Bound { return i - 1 }
    subscript(i: Bound) -> Bound { return i }
    subscript(range: Range<Bound>) -> Range<Bound> { return range }
    func makeIterator() -> _CountingIterator<Bound> { return _CountingIterator<Bound>(_at: lowerBound, _last: upperBound, _done: lowerBound == upperBound, _closed: false) }
}
struct _CountingIterator<Bound: BinaryInteger>: IteratorProtocol {
    typealias Element = Bound
    var _at: Bound
    let _last: Bound
    var _done: Bool
    let _closed: Bool
    mutating func next() -> Bound? {
        if _done { return nil }
        let x = _at
        if _closed && x == _last { _done = true } else {
            _at = x + 1
            if !_closed && _at == _last { _done = true }
        }
        return x
    }
}
struct ClosedRange<Bound: Comparable>: Equatable {
    let lowerBound: Bound
    let upperBound: Bound
    var isEmpty: Bool { return false }
    func contains(_ value: Bound) -> Bool { return value >= lowerBound && value <= upperBound }
    func overlaps(_ other: ClosedRange<Bound>) -> Bool { return lowerBound <= other.upperBound && other.lowerBound <= upperBound }
    var description: String { return "\(lowerBound)...\(upperBound)" }
}
extension ClosedRange: CustomStringConvertible {}
extension ClosedRange: Hashable where Bound: Hashable {}
extension ClosedRange: Sequence where Bound: BinaryInteger {
    typealias Element = Bound
    typealias Iterator = _CountingIterator<Bound>
    var count: Int { return Int(upperBound) - Int(lowerBound) + 1 }
    var first: Bound? { return lowerBound }
    var last: Bound? { return upperBound }
    func randomElement() -> Bound? { return lowerBound + Bound(truncatingIfNeeded: _random() % UInt64(count)) }
    func makeIterator() -> _CountingIterator<Bound> { return _CountingIterator<Bound>(_at: lowerBound, _last: upperBound, _done: false, _closed: true) }
}
struct PartialRangeFrom<Bound: Comparable> {
    let lowerBound: Bound
    func contains(_ value: Bound) -> Bool { return value >= lowerBound }
}
struct PartialRangeUpTo<Bound: Comparable> {
    let upperBound: Bound
    func contains(_ value: Bound) -> Bool { return value < upperBound }
}
struct PartialRangeThrough<Bound: Comparable> {
    let upperBound: Bound
    func contains(_ value: Bound) -> Bool { return value <= upperBound }
}

// ---- arrays

@_prim("buffer") struct _Buffer<Element> {}
@_prim("pointer") struct UnsafeMutablePointer<Pointee> {
    var pointee: Pointee {
        get { return _load(self) }
        nonmutating set { _store(self, newValue) }
    }
}

@_silgen_name("sw_index_fault") func _indexFault() -> Never

struct Array<Element>: MutableCollection, RangeReplaceableCollection, RandomAccessCollection, ExpressibleByArrayLiteral {
    typealias Index = Int
    typealias SubSequence = ArraySlice<Element>
    typealias Iterator = _ArrayIterator<Element>
    var _buffer: _Buffer<Element>

    init() { _buffer = _bufferMake<Element>(0) }
    init(repeating value: Element, count: Int) {
        if count < 0 { fatalError("Can't construct Array with count < 0") }
        _buffer = _bufferMake<Element>(count)
        for i in 0..<count { _initialize(_bufferAt(_buffer, i), value) }
        _bufferSetCount(_buffer, count)
    }
    init(_ other: Array<Element>) { _buffer = other._buffer }
    init<S: Sequence>(_ elements: S) where S.Element == Element {
        _buffer = _bufferMake<Element>(0)
        for x in elements { append(x) }
    }
    var count: Int { return _bufferCount(_buffer) }
    var capacity: Int { return _bufferCapacity(_buffer) }
    var isEmpty: Bool { return _bufferCount(_buffer) == 0 }
    var startIndex: Int { return 0 }
    var endIndex: Int { return _bufferCount(_buffer) }
    var indices: Range<Int> { return 0..<_bufferCount(_buffer) }
    var first: Element? { return isEmpty ? nil : self[0] }
    var last: Element? { return isEmpty ? nil : self[count - 1] }
    func index(after i: Int) -> Int { return i + 1 }
    func index(before i: Int) -> Int { return i - 1 }
    func index(_ i: Int, offsetBy n: Int) -> Int { return i + n }
    func distance(from a: Int, to b: Int) -> Int { return b - a }
    func makeIterator() -> _ArrayIterator<Element> { return _ArrayIterator<Element>(_buffer: _buffer, _at: 0, _end: _bufferCount(_buffer)) }

    // Room for `needed` elements that nobody else holds.
    mutating func _own(_ needed: Int) {
        let have = _bufferCapacity(_buffer)
        if _bufferUnique(_buffer) && needed <= have { return }
        let n = _bufferCount(_buffer)
        let grown = needed <= have ? have : needed > have * 2 ? needed : have * 2
        let next = _bufferMake<Element>(grown < 4 ? 4 : grown)
        if _bufferUnique(_buffer) {
            _bufferMove(next, 0, _buffer, 0, n)
            _bufferSetCount(_buffer, 0)
        } else {
            for i in 0..<n { _initialize(_bufferAt(next, i), _load(_bufferAt(_buffer, i))) }
        }
        _bufferSetCount(next, n)
        _buffer = next
    }
    subscript(index: Int) -> Element {
        get {
            if index < 0 || index >= _bufferCount(_buffer) { _indexFault() }
            return _load(_bufferAt(_buffer, index))
        }
        unsafeAddress {
            if index < 0 || index >= _bufferCount(_buffer) { _indexFault() }
            if !_bufferUnique(_buffer) { _own(_bufferCount(_buffer)) }
            return _bufferAt(_buffer, index)
        }
    }
    subscript(range: Range<Int>) -> ArraySlice<Element> {
        get {
            if range.lowerBound < 0 || range.upperBound > count { _indexFault() }
            return ArraySlice<Element>(_base: self, startIndex: range.lowerBound, endIndex: range.upperBound)
        }
        set { replaceSubrange(range, with: newValue) }
    }
    mutating func reserveCapacity(_ n: Int) { if n > capacity || !_bufferUnique(_buffer) { _own(n > count ? n : count) } }
    mutating func append(_ value: Element) {
        let n = _bufferCount(_buffer)
        _own(n + 1)
        _initialize(_bufferAt(_buffer, n), value)
        _bufferSetCount(_buffer, n + 1)
    }
    mutating func append<S: Sequence>(contentsOf other: S) where S.Element == Element { for x in other { append(x) } }
    mutating func insert(_ value: Element, at i: Int) {
        let n = count
        if i < 0 || i > n { _indexFault() }
        _own(n + 1)
        _bufferMove(_buffer, i + 1, _buffer, i, n - i)
        _initialize(_bufferAt(_buffer, i), value)
        _bufferSetCount(_buffer, n + 1)
    }
    mutating func insert<S: Sequence>(contentsOf other: S, at i: Int) where S.Element == Element { replaceSubrange(i..<i, with: other) }
    @discardableResult mutating func remove(at i: Int) -> Element {
        let n = count
        if i < 0 || i >= n { _indexFault() }
        _own(n)
        let x = _take(_bufferAt(_buffer, i))
        _bufferMove(_buffer, i, _buffer, i + 1, n - i - 1)
        _bufferSetCount(_buffer, n - 1)
        return x
    }
    @discardableResult mutating func removeFirst() -> Element {
        if isEmpty { fatalError("Can't remove first element from an empty collection") }
        return remove(at: 0)
    }
    @discardableResult mutating func removeLast() -> Element {
        if isEmpty { fatalError("Can't remove last element from an empty collection") }
        return remove(at: count - 1)
    }
    mutating func popLast() -> Element? { return isEmpty ? nil : remove(at: count - 1) }
    mutating func removeFirst(_ n: Int) { removeSubrange(0..<n) }
    mutating func removeLast(_ n: Int) { removeSubrange((count - n)..<count) }
    mutating func removeSubrange(_ range: Range<Int>) { replaceSubrange(range, with: [Element]()) }
    mutating func removeAll(keepingCapacity: Bool = false) { _buffer = _bufferMake<Element>(0) }
    mutating func removeAll(where shouldBeRemoved: (Element) throws -> Bool) rethrows {
        var out = [Element]()
        for x in self { if !(try shouldBeRemoved(x)) { out.append(x) } }
        self = out
    }
    mutating func replaceSubrange<S: Sequence>(_ range: Range<Int>, with other: S) where S.Element == Element {
        if range.lowerBound < 0 || range.upperBound > count { _indexFault() }
        var out = [Element]()
        out.reserveCapacity(count)
        for i in 0..<range.lowerBound { out.append(self[i]) }
        for x in other { out.append(x) }
        for i in range.upperBound..<count { out.append(self[i]) }
        self = out
    }
    @discardableResult mutating func partition(by belongsInSecondPartition: (Element) throws -> Bool) rethrows -> Int {
        var i = 0
        var j = count
        while true {
            while i < j {
                if try belongsInSecondPartition(self[i]) { break }
                i += 1
            }
            if i >= j { return i }
            j -= 1
            while i < j {
                if !(try belongsInSecondPartition(self[j])) { break }
                j -= 1
            }
            if i >= j { return i }
            swapAt(i, j)
            i += 1
        }
    }
    mutating func swapAt(_ i: Int, _ j: Int) {
        if i == j { return }
        let x = self[i]
        self[i] = self[j]
        self[j] = x
    }
    mutating func reverse() {
        var i = 0
        var j = count - 1
        while i < j {
            swapAt(i, j)
            i += 1
            j -= 1
        }
    }
    mutating func shuffle() {
        var n = count
        while n > 1 {
            swapAt(n - 1, Int(_random() % UInt64(n)))
            n -= 1
        }
    }
    // Merges runs, from pairs up: equal elements keep their order.
    mutating func sort(by areInIncreasingOrder: (Element, Element) throws -> Bool) rethrows {
        let n = count
        var from = self
        // short runs by insertion
        var start = 0
        while start < n {
            let end = start + 8 < n ? start + 8 : n
            var i = start + 1
            while i < end {
                let x = from[i]
                var j = i
                while j > start && (try areInIncreasingOrder(x, from[j - 1])) {
                    from[j] = from[j - 1]
                    j -= 1
                }
                from[j] = x
                i += 1
            }
            start = end
        }
        var width = 8
        while width < n {
            var to = [Element]()
            to.reserveCapacity(n)
            var at = 0
            while at < n {
                let middle = at + width < n ? at + width : n
                let end = at + 2 * width < n ? at + 2 * width : n
                var i = at
                var j = middle
                while i < middle || j < end {
                    if j >= end || (i < middle && !(try areInIncreasingOrder(from[j], from[i]))) {
                        to.append(from[i])
                        i += 1
                    } else {
                        to.append(from[j])
                        j += 1
                    }
                }
                at = end
            }
            from = to
            width *= 2
        }
        self = from
    }
    static func + (a: Array<Element>, b: Array<Element>) -> Array<Element> {
        var out = a
        out.append(contentsOf: b)
        return out
    }
    static func += (a: inout Array<Element>, b: Array<Element>) { a.append(contentsOf: b) }
    static func += (a: inout Array<Element>, b: ArraySlice<Element>) { a.append(contentsOf: b) }
}
extension Array where Element: Comparable {
    mutating func sort() { sort(by: { $0 < $1 }) }
}
extension Array: Equatable where Element: Equatable {
    static func == (a: Array<Element>, b: Array<Element>) -> Bool {
        let n = a.count
        if n != b.count { return false }
        for i in 0..<n { if a[i] != b[i] { return false } }
        return true
    }
}
extension Array: Hashable where Element: Hashable {
    func hash(into hasher: inout Hasher) {
        hasher._mix(count)
        for x in self { hasher.combine(x) }
    }
}
struct _ArrayIterator<Element>: IteratorProtocol {
    let _buffer: _Buffer<Element>
    var _at: Int
    let _end: Int
    mutating func next() -> Element? {
        if _at == _end { return nil }
        _at &+= 1
        return _load(_bufferAt(_buffer, _at &- 1))
    }
}
struct ArraySlice<Element>: MutableCollection, RandomAccessCollection {
    typealias Index = Int
    typealias SubSequence = ArraySlice<Element>
    typealias Iterator = _ArrayIterator<Element>
    var _base: [Element]
    var startIndex: Int
    var endIndex: Int
    var count: Int { return endIndex - startIndex }
    var isEmpty: Bool { return endIndex == startIndex }
    var indices: Range<Int> { return startIndex..<endIndex }
    func index(after i: Int) -> Int { return i + 1 }
    func index(before i: Int) -> Int { return i - 1 }
    func makeIterator() -> _ArrayIterator<Element> { return _ArrayIterator<Element>(_buffer: _base._buffer, _at: startIndex, _end: endIndex) }
    subscript(index: Int) -> Element {
        get {
            if index < startIndex || index >= endIndex { _indexFault() }
            return _base[index]
        }
        set {
            if index < startIndex || index >= endIndex { _indexFault() }
            _base[index] = newValue
        }
    }
    subscript(range: Range<Int>) -> ArraySlice<Element> {
        if range.lowerBound < startIndex || range.upperBound > endIndex { _indexFault() }
        return ArraySlice<Element>(_base: _base, startIndex: range.lowerBound, endIndex: range.upperBound)
    }
    mutating func append(_ value: Element) {
        var own = Array<Element>(self)
        own.append(value)
        self = ArraySlice<Element>(_base: own, startIndex: 0, endIndex: own.count)
    }
    mutating func popFirst() -> Element? {
        if isEmpty { return nil }
        startIndex += 1
        return _base[startIndex - 1]
    }
    @discardableResult mutating func removeFirst() -> Element { return popFirst()! }
    mutating func popLast() -> Element? {
        if isEmpty { return nil }
        endIndex -= 1
        return _base[endIndex]
    }
    @discardableResult mutating func removeLast() -> Element { return popLast()! }
}
extension ArraySlice: Equatable where Element: Equatable {
    static func == (a: ArraySlice<Element>, b: ArraySlice<Element>) -> Bool { return Array<Element>(a) == Array<Element>(b) }
}
typealias ContiguousArray<T> = Array<T>

// ---- dictionaries and sets: the entries side by side, and a table of where each is

struct _Table {
    var hashes: [Int] = []
    var slots: [Int32] = []      // 0: free; else the entry's place + 1
    func _begin(_ hash: Int) -> Int { return hash & (slots.count - 1) }
    mutating func add(_ hash: Int) {
        hashes.append(hash)
        if hashes.count * 4 > slots.count * 3 {
            slots = [Int32](repeating: 0, count: slots.count == 0 ? 8 : slots.count * 2)
            for i in 0..<hashes.count { _put(hashes[i], i) }
        } else { _put(hash, hashes.count - 1) }
    }
    mutating func _put(_ hash: Int, _ entry: Int) {
        var s = _begin(hash)
        while slots[s] != 0 { s = (s + 1) & (slots.count - 1) }
        slots[s] = Int32(entry + 1)
    }
    func _slot(of entry: Int) -> Int {
        var s = _begin(hashes[entry])
        while slots[s] != Int32(entry + 1) { s = (s + 1) & (slots.count - 1) }
        return s
    }
    // The last entry takes the place of the one removed.
    mutating func remove(_ entry: Int) {
        let last = hashes.count - 1
        if entry != last { slots[_slot(of: last)] = Int32(entry + 1) }
        var hole = entry == last ? _slot(of: entry) : _slotOfFirst(entry)
        if entry != last { hashes[entry] = hashes[last] }
        hashes.removeLast()
        slots[hole] = 0
        var s = (hole + 1) & (slots.count - 1)
        while slots[s] != 0 {
            let home = _begin(hashes[Int(slots[s]) - 1])
            if ((s - home) & (slots.count - 1)) >= ((s - hole) & (slots.count - 1)) {
                slots[hole] = slots[s]
                slots[s] = 0
                hole = s
            }
            s = (s + 1) & (slots.count - 1)
        }
    }
    func _slotOfFirst(_ entry: Int) -> Int {
        var s = _begin(hashes[entry])
        while slots[s] != Int32(entry + 1) { s = (s + 1) & (slots.count - 1) }
        return s
    }
}

struct Dictionary<Key: Hashable, Value>: Collection, ExpressibleByDictionaryLiteral {
    typealias Element = (key: Key, value: Value)
    typealias Iterator = IndexingIterator<Dictionary<Key, Value>>
    typealias SubSequence = [(key: Key, value: Value)]
    struct Index: Comparable {
        let _at: Int
        static func < (a: Index, b: Index) -> Bool { return a._at < b._at }
    }
    var _keyList: [Key]
    var _valueList: [Value]
    var _table: _Table

    init() {
        _keyList = []
        _valueList = []
        _table = _Table()
    }
    init(minimumCapacity: Int) { self.init() }
    init(_keys: [Key], _values: [Value]) {
        self.init()
        for i in 0..<_keys.count {
            if _find(_keys[i]) >= 0 { fatalError("Dictionary literal contains duplicate keys") }
            _add(_keys[i], _values[i])
        }
    }
    init<S: Sequence>(uniqueKeysWithValues pairs: S) where S.Element == (Key, Value) {
        self.init()
        for (k, v) in pairs {
            if _find(k) >= 0 { fatalError("Duplicate values for key: '\(k)'") }
            _add(k, v)
        }
    }
    init<S: Sequence>(_ pairs: S, uniquingKeysWith combine: (Value, Value) throws -> Value) rethrows where S.Element == (Key, Value) {
        self.init()
        for (k, v) in pairs {
            let at = _find(k)
            if at >= 0 { _valueList[at] = try combine(_valueList[at], v) } else { _add(k, v) }
        }
    }
    init<S: Sequence>(grouping values: S, by keyForValue: (S.Element) throws -> Key) rethrows where Value == [S.Element] {
        self.init()
        for x in values { self[try keyForValue(x), default: []].append(x) }
    }
    func _find(_ key: Key) -> Int {
        if _keyList.isEmpty { return -1 }
        let hash = _hashOf(key)
        var s = _table._begin(hash)
        while true {
            let e = Int(_table.slots[s])
            if e == 0 { return -1 }
            if _table.hashes[e - 1] == hash && _keyList[e - 1] == key { return e - 1 }
            s = (s + 1) & (_table.slots.count - 1)
        }
    }
    mutating func _add(_ key: Key, _ value: Value) {
        _table.add(_hashOf(key))
        _keyList.append(key)
        _valueList.append(value)
    }
    mutating func _remove(_ at: Int) {
        _table.remove(at)
        let last = _keyList.count - 1
        if at != last {
            _keyList.swapAt(at, last)
            _valueList.swapAt(at, last)
        }
        _keyList.removeLast()
        _valueList.removeLast()
    }
    var count: Int { return _keyList.count }
    var isEmpty: Bool { return _keyList.isEmpty }
    var keys: [Key] { return _keyList }
    var values: [Value] { return _valueList }
    var startIndex: Index { return Index(_at: 0) }
    var endIndex: Index { return Index(_at: _keyList.count) }
    func index(after i: Index) -> Index { return Index(_at: i._at + 1) }
    func index(forKey key: Key) -> Index? {
        let at = _find(key)
        return at < 0 ? nil : Index(_at: at)
    }
    func makeIterator() -> IndexingIterator<Dictionary<Key, Value>> { return IndexingIterator<Dictionary<Key, Value>>(_base: self, _at: startIndex) }
    subscript(i: Index) -> (key: Key, value: Value) { return (key: _keyList[i._at], value: _valueList[i._at]) }
    subscript(key: Key) -> Value? {
        get {
            let at = _find(key)
            return at < 0 ? nil : _valueList[at]
        }
        set {
            let at = _find(key)
            if let x = newValue {
                if at < 0 { _add(key, x) } else { _valueList[at] = x }
            } else if at >= 0 { _remove(at) }
        }
    }
    subscript(key: Key, default value: @autoclosure () -> Value) -> Value {
        get {
            let at = _find(key)
            return at < 0 ? value() : _valueList[at]
        }
        unsafeAddress {
            var at = _find(key)
            if at < 0 {
                _add(key, value())
                at = _keyList.count - 1
            }
            _valueList._own(_valueList.count)
            return _bufferAt(_valueList._buffer, at)
        }
    }
    @discardableResult mutating func updateValue(_ value: Value, forKey key: Key) -> Value? {
        let old = self[key]
        self[key] = .some(value)
        return old
    }
    @discardableResult mutating func removeValue(forKey key: Key) -> Value? {
        let at = _find(key)
        if at < 0 { return nil }
        let old = _valueList[at]
        _remove(at)
        return old
    }
    @discardableResult mutating func remove(at i: Index) -> (key: Key, value: Value) {
        let old = self[i]
        _remove(i._at)
        return old
    }
    mutating func removeAll(keepingCapacity: Bool = false) { self = Dictionary<Key, Value>() }
    func mapValues<T>(_ transform: (Value) throws -> T) rethrows -> [Key: T] {
        var out = [Key: T]()
        for i in 0..<_keyList.count { out._add(_keyList[i], try transform(_valueList[i])) }
        return out
    }
    func compactMapValues<T>(_ transform: (Value) throws -> T?) rethrows -> [Key: T] {
        var out = [Key: T]()
        for i in 0..<_keyList.count { if let x = try transform(_valueList[i]) { out._add(_keyList[i], x) } }
        return out
    }
    func filter(_ isIncluded: ((key: Key, value: Value)) throws -> Bool) rethrows -> [Key: Value] {
        var out = [Key: Value]()
        for x in self { if try isIncluded(x) { out._add(x.key, x.value) } }
        return out
    }
    mutating func merge(_ other: [Key: Value], uniquingKeysWith combine: (Value, Value) throws -> Value) rethrows {
        for (k, v) in other {
            let at = _find(k)
            if at >= 0 { _valueList[at] = try combine(_valueList[at], v) } else { _add(k, v) }
        }
    }
    func merging(_ other: [Key: Value], uniquingKeysWith combine: (Value, Value) throws -> Value) rethrows -> [Key: Value] {
        var out = self
        try out.merge(other, uniquingKeysWith: combine)
        return out
    }
}
extension Dictionary: Equatable where Value: Equatable {
    static func == (a: Dictionary<Key, Value>, b: Dictionary<Key, Value>) -> Bool {
        if a.count != b.count { return false }
        for i in 0..<a._keyList.count {
            let at = b._find(a._keyList[i])
            if at < 0 || a._valueList[i] != b._valueList[at] { return false }
        }
        return true
    }
}
extension Dictionary: Hashable where Value: Hashable {
    func hash(into hasher: inout Hasher) {
        var all = 0
        for i in 0..<_keyList.count {
            var h = Hasher()
            h.combine(_keyList[i])
            h.combine(_valueList[i])
            all = all ^ h.finalize()
        }
        hasher._mix(all)
    }
}

struct Set<Element: Hashable>: Collection, Hashable, ExpressibleByArrayLiteral {
    typealias Iterator = _ArrayIterator<Element>
    typealias SubSequence = ArraySlice<Element>
    typealias Index = Int
    var _list: [Element]
    var _table: _Table

    init() {
        _list = []
        _table = _Table()
    }
    init(_elements: [Element]) {
        self.init()
        for x in _elements { insert(x) }
    }
    init<S: Sequence>(_ elements: S) where S.Element == Element {
        self.init()
        for x in elements { insert(x) }
    }
    func _find(_ value: Element) -> Int {
        if _list.isEmpty { return -1 }
        let hash = _hashOf(value)
        var s = _table._begin(hash)
        while true {
            let e = Int(_table.slots[s])
            if e == 0 { return -1 }
            if _table.hashes[e - 1] == hash && _list[e - 1] == value { return e - 1 }
            s = (s + 1) & (_table.slots.count - 1)
        }
    }
    var count: Int { return _list.count }
    var isEmpty: Bool { return _list.isEmpty }
    var startIndex: Int { return 0 }
    var endIndex: Int { return _list.count }
    func index(after i: Int) -> Int { return i + 1 }
    subscript(i: Int) -> Element { return _list[i] }
    subscript(range: Range<Int>) -> ArraySlice<Element> { return _list[range] }
    func makeIterator() -> _ArrayIterator<Element> { return _list.makeIterator() }
    func contains(_ value: Element) -> Bool { return _find(value) >= 0 }
    @discardableResult mutating func insert(_ value: Element) -> (inserted: Bool, memberAfterInsert: Element) {
        let at = _find(value)
        if at >= 0 { return (inserted: false, memberAfterInsert: _list[at]) }
        _table.add(_hashOf(value))
        _list.append(value)
        return (inserted: true, memberAfterInsert: value)
    }
    @discardableResult mutating func update(with value: Element) -> Element? {
        let at = _find(value)
        if at < 0 {
            insert(value)
            return nil
        }
        let old = _list[at]
        _list[at] = value
        return old
    }
    @discardableResult mutating func remove(_ value: Element) -> Element? {
        let at = _find(value)
        if at < 0 { return nil }
        let old = _list[at]
        _table.remove(at)
        let last = _list.count - 1
        if at != last { _list.swapAt(at, last) }
        _list.removeLast()
        return old
    }
    mutating func popFirst() -> Element? { return isEmpty ? nil : remove(_list[0]) }
    @discardableResult mutating func removeFirst() -> Element { return remove(_list[0])! }
    mutating func removeAll(keepingCapacity: Bool = false) { self = Set<Element>() }
    func filter(_ isIncluded: (Element) throws -> Bool) rethrows -> Set<Element> {
        var out = Set<Element>()
        for x in _list { if try isIncluded(x) { out.insert(x) } }
        return out
    }
    mutating func formUnion<S: Sequence>(_ other: S) where S.Element == Element { for x in other { insert(x) } }
    mutating func subtract<S: Sequence>(_ other: S) where S.Element == Element { for x in other { remove(x) } }
    mutating func formIntersection<S: Sequence>(_ other: S) where S.Element == Element { self = intersection(other) }
    mutating func formSymmetricDifference(_ other: Set<Element>) { self = symmetricDifference(other) }
    func union<S: Sequence>(_ other: S) -> Set<Element> where S.Element == Element {
        var out = self
        for x in other { out.insert(x) }
        return out
    }
    func intersection<S: Sequence>(_ other: S) -> Set<Element> where S.Element == Element {
        var out = Set<Element>()
        for x in other { if contains(x) { out.insert(x) } }
        return out
    }
    func subtracting<S: Sequence>(_ other: S) -> Set<Element> where S.Element == Element {
        var out = self
        for x in other { out.remove(x) }
        return out
    }
    func symmetricDifference(_ other: Set<Element>) -> Set<Element> { return subtracting(other).union(other.subtracting(self)) }
    func isSubset(of other: Set<Element>) -> Bool {
        for x in _list { if !other.contains(x) { return false } }
        return true
    }
    func isSuperset(of other: Set<Element>) -> Bool { return other.isSubset(of: self) }
    func isStrictSubset(of other: Set<Element>) -> Bool { return count < other.count && isSubset(of: other) }
    func isDisjoint(with other: Set<Element>) -> Bool {
        for x in _list { if other.contains(x) { return false } }
        return true
    }
    static func == (a: Set<Element>, b: Set<Element>) -> Bool { return a.count == b.count && a.isSubset(of: b) }
    func hash(into hasher: inout Hasher) {
        var all = 0
        for x in _list { all = all ^ _hashOf(x) }
        hasher._mix(all)
    }
}

// ---- text: UTF-8, and its characters found as they are asked for

@_silgen_name("sw_string_size") func _stringSize(_ s: String) -> Int
@_silgen_name("sw_string_byte") func _stringByte(_ s: String, _ at: Int) -> UInt8
@_silgen_name("sw_string_count") func _stringCount(_ s: String) -> Int
@_silgen_name("sw_string_next") func _stringNext(_ s: String, _ at: Int) -> Int
@_silgen_name("sw_string_before") func _stringBefore(_ s: String, _ at: Int) -> Int
@_silgen_name("sw_string_part") func _stringPart(_ s: String, _ from: Int, _ to: Int) -> String
@_silgen_name("sw_string_less") func _stringLess(_ a: String, _ b: String) -> Bool
@_silgen_name("sw_string_find") func _stringFind(_ s: String, _ what: String, _ from: Int) -> Int
@_silgen_name("sw_string_upper") func _stringUpper(_ s: String) -> String
@_silgen_name("sw_string_lower") func _stringLower(_ s: String) -> String
@_silgen_name("sw_string_quoted") func _stringQuoted(_ s: String) -> String
@_silgen_name("sw_string_append") func _stringAppend(_ s: inout String, _ t: String)
@_silgen_name("sw_string_of_bytes") func _stringOfBytes(_ bytes: UnsafeMutablePointer<UInt8>, _ count: Int) -> String
@_silgen_name("sw_string_is_utf8") func _stringIsUTF8(_ s: String) -> Bool
@_silgen_name("sw_scalar_at") func _scalarAt(_ s: String, _ at: Int) -> UInt32
@_silgen_name("sw_scalar_after") func _scalarAfter(_ s: String, _ at: Int) -> Int
@_silgen_name("sw_scalar_text") func _scalarText(_ value: UInt32) -> String
@_silgen_name("sw_integer_text") func _integerText(_ magnitude: UInt, _ negative: Bool, _ radix: Int, _ uppercase: Bool) -> String
@_silgen_name("sw_fixed_text") func _fixedText(_ x: Double, _ decimals: Int, _ form: UInt8) -> String
@_silgen_name("sw_read_line") func _readLine() -> String
@_silgen_name("sw_line_read") func _lineRead() -> Bool

enum Unicode {
    struct Scalar: Hashable, Comparable, CustomStringConvertible {
        let value: UInt32
        init(_value: UInt32) { value = _value }
        init(_ byte: UInt8) { value = UInt32(byte) }
        init?(_ code: UInt32) {
            if code > 0x10ffff || (code >= 0xd800 && code < 0xe000) { return nil }
            value = code
        }
        init?(_ code: Int) { self.init(UInt32(code)) }
        var isASCII: Bool { return value < 128 }
        var description: String { return _scalarText(value) }
        static func < (a: Scalar, b: Scalar) -> Bool { return a.value < b.value }
    }
}
typealias UnicodeScalar = Unicode.Scalar

@_prim("character") struct Character: Hashable, Comparable, LosslessStringConvertible, Sendable {
    init(_ text: String) {
        if text.isEmpty { fatalError("Can't form a Character from an empty String") }
        self = _cast<Character>(text)
    }
    init(_ scalar: Unicode.Scalar) { self = _cast<Character>(_scalarText(scalar.value)) }
    var _text: String { return _cast<String>(self) }
    var _value: UInt32 { return _scalarAt(_cast<String>(self), 0) }
    var description: String { return _text }
    var utf8: String.UTF8View { return _text.utf8 }
    var unicodeScalars: String.UnicodeScalarView { return _text.unicodeScalars }
    var asciiValue: UInt8? { return _value < 128 && _stringSize(_text) == 1 ? UInt8(_value) : _text == "\r\n" ? 10 : nil }
    var isASCII: Bool { return asciiValue != nil }
    var isNumber: Bool { return _value >= 48 && _value <= 57 }
    var isWholeNumber: Bool { return _value >= 48 && _value <= 57 }
    var wholeNumberValue: Int? { return isWholeNumber ? Int(_value) - 48 : nil }
    var isHexDigit: Bool { return hexDigitValue != nil }
    var hexDigitValue: Int? {
        let v = Int(_value)
        return v >= 48 && v <= 57 ? v - 48 : v >= 97 && v <= 102 ? v - 87 : v >= 65 && v <= 70 ? v - 55 : nil
    }
    var isLetter: Bool {
        let v = _value
        return (v >= 65 && v <= 90) || (v >= 97 && v <= 122) || v == 0xaa || v == 0xb5 || v == 0xba || (v >= 0xc0 && v != 0xd7 && v != 0xf7 && v < 0x2000) || (v >= 0x3040 && v < 0xe000)
    }
    var isWhitespace: Bool {
        let v = _value
        return v == 32 || (v >= 9 && v <= 13) || v == 0x85 || v == 0xa0 || v == 0x1680 || (v >= 0x2000 && v <= 0x200a) || v == 0x2028 || v == 0x2029 || v == 0x202f || v == 0x205f || v == 0x3000
    }
    var isNewline: Bool {
        let v = _value
        return (v >= 10 && v <= 13) || v == 0x85 || v == 0x2028 || v == 0x2029
    }
    var isPunctuation: Bool {
        let v = _value
        return (v >= 33 && v <= 47 && v != 36 && v != 43) || v == 58 || v == 59 || v == 63 || v == 64 || (v >= 91 && v <= 93) || v == 95 || v == 123 || v == 125
    }
    var isSymbol: Bool { return "$+<=>^`|~".contains(self) }
    var isUppercase: Bool { return _stringLower(_text) != _text }
    var isLowercase: Bool { return _stringUpper(_text) != _text }
    func uppercased() -> String { return _stringUpper(_text) }
    func lowercased() -> String { return _stringLower(_text) }
}

protocol StringProtocol: Collection, Hashable, Comparable, LosslessStringConvertible {
    var _asString: String { get }
}
@_prim("string") struct String: StringProtocol, BidirectionalCollection, RangeReplaceableCollection, ExpressibleByStringLiteral, CVarArg, TextOutputStream, Sendable {
    typealias Element = Character
    typealias SubSequence = Substring
    typealias Iterator = _CharacterIterator
    struct Index: Hashable, Comparable {
        let _at: Int
        static func < (a: Index, b: Index) -> Bool { return a._at < b._at }
    }
    init() { self = "" }
    init(_ text: Substring) { self = text._text }
    init(_ scalar: Unicode.Scalar) { self = _scalarText(scalar.value) }
    init(repeating text: String, count: Int) {
        self = ""
        for _ in 0..<count { self += text }
    }
    init(repeating c: Character, count: Int) { self.init(repeating: c._text, count: count) }
    init<S: Sequence>(_ characters: S) where S.Element == Character {
        self = ""
        for c in characters { self += c._text }
    }
    init<T: BinaryInteger>(_ value: T, radix: Int, uppercase: Bool = false) { self = _integerText(UInt(value.magnitude), value < 0, radix, uppercase) }
    init<S: Sequence>(decoding bytes: S, as encoding: UTF8.Type) where S.Element == UInt8 {
        let list = Array<UInt8>(bytes)
        self = _stringOfBytes(_bufferAt(list._buffer, 0), list.count)
    }
    init?<S: Sequence>(bytes: S, encoding: String.Encoding) where S.Element == UInt8 {
        let list = Array<UInt8>(bytes)
        let s = _stringOfBytes(_bufferAt(list._buffer, 0), list.count)
        if !_stringIsUTF8(s) { return nil }
        self = s
    }
    init<T: LosslessStringConvertible>(_ value: T) { self = _describe(value) }
    init(format: String, _ values: CVarArg...) { self = _format(format, values) }
    enum Encoding {
        case utf8, ascii, isoLatin1
    }
    var _asString: String { return self }
    var description: String { return self }
    var debugDescription: String { return _stringQuoted(self) }
    var _formatted: _FormatValue { return .text(self) }
    var count: Int { return _stringCount(self) }
    var isEmpty: Bool { return _stringSize(self) == 0 }
    var startIndex: Index { return Index(_at: 0) }
    var endIndex: Index { return Index(_at: _stringSize(self)) }
    func index(after i: Index) -> Index {
        if i._at >= _stringSize(self) { fatalError("String index is out of bounds") }
        return Index(_at: _stringNext(self, i._at))
    }
    func index(before i: Index) -> Index {
        if i._at <= 0 { fatalError("String index is out of bounds") }
        return Index(_at: _stringBefore(self, i._at))
    }
    func makeIterator() -> _CharacterIterator { return _CharacterIterator(_text: self, _at: 0) }
    subscript(i: Index) -> Character {
        if i._at < 0 || i._at >= _stringSize(self) { fatalError("String index is out of bounds") }
        return _cast<Character>(_stringPart(self, i._at, _stringNext(self, i._at)))
    }
    subscript(range: Range<Index>) -> Substring {
        if range.lowerBound._at < 0 || range.upperBound._at > _stringSize(self) { fatalError("String index range is out of bounds") }
        return Substring(_text: _stringPart(self, range.lowerBound._at, range.upperBound._at), _from: range.lowerBound._at)
    }
    var utf8: UTF8View { return UTF8View(_text: self) }
    var utf16: UTF16View { return UTF16View(_text: self) }
    var unicodeScalars: UnicodeScalarView { return UnicodeScalarView(_text: self) }
    mutating func write(_ string: String) { self += string }
    mutating func append(_ text: String) { _stringAppend(&self, text) }
    mutating func append(_ c: Character) { _stringAppend(&self, c._text) }
    mutating func append<S: Sequence>(contentsOf other: S) where S.Element == Character { for c in other { append(c) } }
    mutating func insert(_ c: Character, at i: Index) { self = _stringPart(self, 0, i._at) + c._text + _stringPart(self, i._at, _stringSize(self)) }
    @discardableResult mutating func remove(at i: Index) -> Character {
        let c = self[i]
        self = _stringPart(self, 0, i._at) + _stringPart(self, _stringNext(self, i._at), _stringSize(self))
        return c
    }
    mutating func removeSubrange(_ range: Range<Index>) { self = _stringPart(self, 0, range.lowerBound._at) + _stringPart(self, range.upperBound._at, _stringSize(self)) }
    mutating func replaceSubrange(_ range: Range<Index>, with other: String) { self = _stringPart(self, 0, range.lowerBound._at) + other + _stringPart(self, range.upperBound._at, _stringSize(self)) }
    @discardableResult mutating func removeFirst() -> Character {
        if isEmpty { fatalError("Can't remove first element from an empty collection") }
        return remove(at: startIndex)
    }
    @discardableResult mutating func removeLast() -> Character {
        if isEmpty { fatalError("Can't remove last element from an empty collection") }
        return remove(at: index(before: endIndex))
    }
    mutating func removeFirst(_ n: Int) { self = String(dropFirst(n)) }
    mutating func removeLast(_ n: Int) { self = String(dropLast(n)) }
    mutating func popLast() -> Character? { return isEmpty ? nil : removeLast() }
    mutating func removeAll(keepingCapacity: Bool = false) { self = "" }
    mutating func removeAll(where shouldBeRemoved: (Character) throws -> Bool) rethrows {
        var out = ""
        for c in self { if !(try shouldBeRemoved(c)) { out.append(c) } }
        self = out
    }
    func filter(_ isIncluded: (Character) throws -> Bool) rethrows -> String {
        var out = ""
        for c in self { if try isIncluded(c) { out.append(c) } }
        return out
    }
    func hash(into hasher: inout Hasher) { hasher._mix(_hashOf(self)) }
}
extension StringProtocol {
    func hasPrefix(_ p: String) -> Bool {
        let s = _asString, n = _stringSize(p)
        return n <= _stringSize(s) && _stringPart(s, 0, n) == p
    }
    func hasSuffix(_ p: String) -> Bool {
        let s = _asString, n = _stringSize(p), all = _stringSize(s)
        return n <= all && _stringPart(s, all - n, all) == p
    }
    func contains(_ text: String) -> Bool { return _stringFind(_asString, text, 0) >= 0 }
    func uppercased() -> String { return _stringUpper(_asString) }
    func lowercased() -> String { return _stringLower(_asString) }
    var capitalized: String {
        var out = ""
        var start = true
        for c in _asString {
            out += start ? c.uppercased() : c.lowercased()
            start = c.isWhitespace || c.isPunctuation
        }
        return out
    }
    func split(separator: Character, maxSplits: Int = Int.max, omittingEmptySubsequences: Bool = true) -> [Substring] {
        return split(maxSplits: maxSplits, omittingEmptySubsequences: omittingEmptySubsequences, whereSeparator: { $0 == separator })
    }
    func split(maxSplits: Int = Int.max, omittingEmptySubsequences: Bool = true, whereSeparator isSeparator: (Character) throws -> Bool) rethrows -> [Substring] {
        var out = [Substring]()
        let s = _asString
        let end = _stringSize(s)
        var from = 0
        var at = 0
        var splits = 0
        while at < end {
            let next = _stringNext(s, at)
            if splits < maxSplits && (try isSeparator(_cast<Character>(_stringPart(s, at, next)))) {
                if at > from || !omittingEmptySubsequences {
                    out.append(Substring(_text: _stringPart(s, from, at), _from: from))
                    splits += 1
                }
                from = next
            }
            at = next
        }
        if end > from || !omittingEmptySubsequences { out.append(Substring(_text: _stringPart(s, from, end), _from: from)) }
        return out
    }
    func components(separatedBy separator: String) -> [String] {
        var out = [String]()
        let s = _asString
        let n = _stringSize(separator)
        var from = 0
        while n > 0 {
            let at = _stringFind(s, separator, from)
            if at < 0 { break }
            out.append(_stringPart(s, from, at))
            from = at + n
        }
        out.append(_stringPart(s, from, _stringSize(s)))
        return out
    }
    func replacingOccurrences(of what: String, with other: String) -> String { return components(separatedBy: what).joined(separator: other) }
    func trimmingCharacters(in set: CharacterSet) -> String {
        let s = _asString
        var from = 0
        var to = _stringSize(s)
        while from < to && set.contains(Unicode.Scalar(_value: _scalarAt(s, from))) { from = _scalarAfter(s, from) }
        while to > from {
            let before = _stringBefore(s, to)
            if !set.contains(Unicode.Scalar(_value: _scalarAt(s, before))) { break }
            to = before
        }
        return _stringPart(s, from, to)
    }
    func padding(toLength n: Int, withPad pad: String, startingAt: Int) -> String {
        var out = _asString
        if out.count >= n { return String(out.prefix(n)) }
        let fill = Array<Character>(pad)
        var at = startingAt
        while out.count < n {
            out.append(fill[at % fill.count])
            at += 1
        }
        return out
    }
}
struct CharacterSet {
    let _holds: (Unicode.Scalar) -> Bool
    init(charactersIn text: String) {
        _holds = { x in
            for s in text.unicodeScalars { if s == x { return true } }
            return false
        }
    }
    init(_holds: @escaping (Unicode.Scalar) -> Bool) { self._holds = _holds }
    func contains(_ x: Unicode.Scalar) -> Bool { return _holds(x) }
    static var whitespaces: CharacterSet { return CharacterSet(_holds: { x in x.value == 32 || x.value == 9 || x.value == 0xa0 }) }
    static var newlines: CharacterSet { return CharacterSet(_holds: { x in Character(x).isNewline }) }
    static var whitespacesAndNewlines: CharacterSet { return CharacterSet(_holds: { x in Character(x).isWhitespace }) }
    static var decimalDigits: CharacterSet { return CharacterSet(_holds: { x in x.value >= 48 && x.value <= 57 }) }
    static var letters: CharacterSet { return CharacterSet(_holds: { x in Character(x).isLetter }) }
    static var alphanumerics: CharacterSet { return CharacterSet(_holds: { x in Character(x).isLetter || Character(x).isNumber }) }
    static var punctuationCharacters: CharacterSet { return CharacterSet(_holds: { x in Character(x).isPunctuation }) }
    var inverted: CharacterSet {
        let mine = _holds
        return CharacterSet(_holds: { x in !mine(x) })
    }
}
extension String {
    static func < (a: String, b: String) -> Bool { return _stringLess(a, b) }
}
extension Character {
    static func < (a: Character, b: Character) -> Bool { return _stringLess(a._text, b._text) }
}
struct _CharacterIterator: IteratorProtocol {
    typealias Element = Character
    let _text: String
    var _at: Int
    mutating func next() -> Character? {
        if _at >= _stringSize(_text) { return nil }
        let from = _at
        _at = _stringNext(_text, from)
        return _cast<Character>(_stringPart(_text, from, _at))
    }
}
// A part of a String: its text, and where in the String it began, so that the String's indices are its own.
struct Substring: StringProtocol, BidirectionalCollection, CustomDebugStringConvertible, CVarArg {
    typealias Element = Character
    typealias SubSequence = Substring
    typealias Iterator = _CharacterIterator
    typealias Index = String.Index
    var _text: String
    var _from: Int
    init(_text: String, _from: Int) {
        self._text = _text
        self._from = _from
    }
    init(_ text: String) {
        _text = text
        _from = 0
    }
    var _asString: String { return _text }
    var description: String { return _text }
    var debugDescription: String { return _stringQuoted(_text) }
    var _formatted: _FormatValue { return .text(_text) }
    var count: Int { return _stringCount(_text) }
    var isEmpty: Bool { return _stringSize(_text) == 0 }
    var startIndex: String.Index { return String.Index(_at: _from) }
    var endIndex: String.Index { return String.Index(_at: _from + _stringSize(_text)) }
    func index(after i: String.Index) -> String.Index { return String.Index(_at: _from + _stringNext(_text, i._at - _from)) }
    func index(before i: String.Index) -> String.Index { return String.Index(_at: _from + _stringBefore(_text, i._at - _from)) }
    func makeIterator() -> _CharacterIterator { return _CharacterIterator(_text: _text, _at: 0) }
    var utf8: String.UTF8View { return _text.utf8 }
    var utf16: String.UTF16View { return _text.utf16 }
    subscript(i: String.Index) -> Character { return _text[String.Index(_at: i._at - _from)] }
    subscript(range: Range<String.Index>) -> Substring {
        if range.lowerBound._at < _from || range.upperBound._at > _from + _stringSize(_text) { fatalError("String index range is out of bounds") }
        return Substring(_text: _stringPart(_text, range.lowerBound._at - _from, range.upperBound._at - _from), _from: range.lowerBound._at)
    }
    mutating func removeFirst() -> Character {
        let c = self[startIndex]
        self = self[index(after: startIndex)..<endIndex]
        return c
    }
    mutating func popFirst() -> Character? { return isEmpty ? nil : removeFirst() }
    static func == (a: Substring, b: Substring) -> Bool { return a._text == b._text }
    static func == (a: Substring, b: String) -> Bool { return a._text == b }
    static func == (a: String, b: Substring) -> Bool { return a == b._text }
    static func < (a: Substring, b: Substring) -> Bool { return _stringLess(a._text, b._text) }
    static func + (a: String, b: Substring) -> String { return a + b._text }
    static func + (a: Substring, b: String) -> String { return a._text + b }
    static func += (a: inout String, b: Substring) { a += b._text }
    func hash(into hasher: inout Hasher) { hasher.combine(_text) }
}
enum UTF8 {}
extension String {
    struct UTF8View: Collection {
        typealias Element = UInt8
        typealias Index = Int
        typealias SubSequence = [UInt8]
        typealias Iterator = IndexingIterator<UTF8View>
        let _text: String
        var count: Int { return _stringSize(_text) }
        var startIndex: Int { return 0 }
        var endIndex: Int { return _stringSize(_text) }
        func index(after i: Int) -> Int { return i + 1 }
        subscript(i: Int) -> UInt8 { return _stringByte(_text, i) }
        subscript(range: Range<Int>) -> [UInt8] { return range.map({ _stringByte(_text, $0) }) }
        func makeIterator() -> IndexingIterator<UTF8View> { return IndexingIterator<UTF8View>(_base: self, _at: 0) }
    }
    struct UnicodeScalarView: Collection {
        typealias Element = Unicode.Scalar
        typealias Index = String.Index
        typealias SubSequence = [Unicode.Scalar]
        typealias Iterator = IndexingIterator<UnicodeScalarView>
        let _text: String
        var startIndex: String.Index { return String.Index(_at: 0) }
        var endIndex: String.Index { return String.Index(_at: _stringSize(_text)) }
        func index(after i: String.Index) -> String.Index { return String.Index(_at: _scalarAfter(_text, i._at)) }
        subscript(i: String.Index) -> Unicode.Scalar { return Unicode.Scalar(_value: _scalarAt(_text, i._at)) }
        subscript(range: Range<String.Index>) -> [Unicode.Scalar] {
            var out = [Unicode.Scalar]()
            for s in _stringPart(_text, range.lowerBound._at, range.upperBound._at).unicodeScalars { out.append(s) }
            return out
        }
        func makeIterator() -> IndexingIterator<UnicodeScalarView> { return IndexingIterator<UnicodeScalarView>(_base: self, _at: startIndex) }
    }
    struct UTF16View: Sequence {
        typealias Element = UInt16
        struct Iterator: IteratorProtocol {
            typealias Element = UInt16
            let _text: String
            var _at: Int
            var _second: UInt16
            mutating func next() -> UInt16? {
                if _second != 0 {
                    let x = _second
                    _second = 0
                    return x
                }
                if _at >= _stringSize(_text) { return nil }
                let v = _scalarAt(_text, _at)
                _at = _scalarAfter(_text, _at)
                if v < 0x10000 { return UInt16(v) }
                _second = UInt16(0xdc00 + ((v - 0x10000) & 0x3ff))
                return UInt16(0xd800 + ((v - 0x10000) >> 10))
            }
        }
        let _text: String
        func makeIterator() -> Iterator { return Iterator(_text: _text, _at: 0, _second: 0) }
        var count: Int {
            var n = 0
            for _ in self { n += 1 }
            return n
        }
    }
}

// `%5.2f`, `%@`, `%04d`, `%x` ... with the values given.
func _format(_ format: String, _ values: [CVarArg]) -> String {
    var out = ""
    var at = 0
    var next = 0
    let end = _stringSize(format)
    while at < end {
        let c = _stringByte(format, at)
        if c != 37 {
            let from = at
            while at < end && _stringByte(format, at) != 37 { at += 1 }
            out += _stringPart(format, from, at)
            continue
        }
        at += 1
        var left = false, zero = false, plus = false, space = false, sharp = false
        while at < end {
            let f = _stringByte(format, at)
            if f == 45 { left = true } else if f == 48 { zero = true } else if f == 43 { plus = true } else if f == 32 { space = true } else if f == 35 { sharp = true } else { break }
            at += 1
        }
        var width = 0
        while at < end && _stringByte(format, at) >= 48 && _stringByte(format, at) <= 57 {
            width = width * 10 + Int(_stringByte(format, at)) - 48
            at += 1
        }
        var decimals = -1
        if at < end && _stringByte(format, at) == 46 {
            at += 1
            decimals = 0
            while at < end && _stringByte(format, at) >= 48 && _stringByte(format, at) <= 57 {
                decimals = decimals * 10 + Int(_stringByte(format, at)) - 48
                at += 1
            }
        }
        while at < end && (_stringByte(format, at) == 108 || _stringByte(format, at) == 104 || _stringByte(format, at) == 113 || _stringByte(format, at) == 122) { at += 1 }
        if at >= end { break }
        let kind = _stringByte(format, at)
        at += 1
        if kind == 37 {
            out += "%"
            continue
        }
        if next >= values.count { fatalError("String(format:) is given too few values") }
        let value = values[next]._formatted
        next += 1
        var sign = ""
        var text = ""
        switch value {
        case .text(let s): text = decimals >= 0 && kind != 64 ? _stringPart(s, 0, decimals < _stringSize(s) ? decimals : _stringSize(s)) : s
        case .integer(let n, let bits):
            if kind == 100 || kind == 105 || kind == 64 {
                text = _integerText(n < 0 ? 0 &- UInt(truncatingIfNeeded: n) : UInt(n), false, 10, false)
                sign = n < 0 ? "-" : plus ? "+" : space ? " " : ""
            } else if kind == 99 { text = _scalarText(UInt32(truncatingIfNeeded: n)) } else {
                let u = bits == 64 ? UInt(truncatingIfNeeded: n) : UInt(truncatingIfNeeded: n) & 0xffffffff
                text = _integerText(u, false, kind == 120 || kind == 88 ? 16 : kind == 111 ? 8 : 10, kind == 88)
                if sharp && u != 0 { sign = kind == 120 ? "0x" : kind == 88 ? "0X" : "" }
            }
            while _stringSize(text) < decimals { text = "0" + text }
        case .float(let x):
            text = _fixedText(fabs(x), decimals < 0 ? 6 : decimals, kind)
            sign = _doubleBits(x) >> 63 != 0 ? "-" : plus ? "+" : space ? " " : ""
        }
        var fill = width - sign.count - text.count
        if fill < 0 { fill = 0 }
        if left { out += sign + text + String(repeating: " ", count: fill) } else if zero { out += sign + String(repeating: "0", count: fill) + text } else {
            out += String(repeating: " ", count: fill) + sign + text
        }
    }
    return out
}

// ---- input

func readLine(strippingNewline: Bool = true) -> String? {
    let s = _readLine()
    if !_lineRead() { return nil }
    return strippingNewline ? s : s + "\n"
}
enum CommandLine {
    static var arguments: [String] { return [String](_argumentList().components(separatedBy: "\u{1}")) }
}
@_silgen_name("sw_arguments") func _argumentList() -> String

struct ObjectIdentifier: Hashable {
    let _value: UInt
    init(_ object: AnyObject) { _value = _objectNumber(object) }
}
