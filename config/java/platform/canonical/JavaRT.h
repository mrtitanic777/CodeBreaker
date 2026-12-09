#ifndef JAVART_H
#define JAVART_H
// CodeBreaker runtime prelude -- shims for Java stdlib statics. #included by every .cpp.
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <math.h>
#include <string>
#include <sstream>
#include <typeinfo>
#include <vector>
#include "JavaString.h"
#include "JArray.h"
#include "JIterator.h"
#include "JList.h"
#include "JSet.h"
#include "JMap.h"

// --- Guest-throw tracer -------------------------------------------------------------------------
// On the target console/emulator a C++ `throw` is a NO-OP that does NOT unwind: execution falls
// through the throw with corrupted state (a null result, a half-updated object) and crashes later,
// far from the cause. `throw` is therefore the single most recurring source of hard-to-locate
// crashes on this port. The converter prefixes EVERY emitted `throw` with CBJ_GUEST_THROW() so the
// instant a landmine actually fires, the debug log names its exact file:line -- turning the opaque
// "Guest attempted to throw a C++ exception!" into an actionable location. Stays silent until a
// throw truly executes (correct paths never throw), so it costs nothing in the common case.
#if defined(_XBOX) || defined(_WIN32)
extern "C" unsigned long __cdecl DbgPrint(const char* Format, ...);   // kernel debug print (Nexia360 surfaces this)
inline void cbj_guest_throw_trace(const char* f, int line) {
	// Route through DbgPrint, NOT OutputDebugStringA: Nexia360 SWALLOWS the OutputDebugString channel but
	// DOES surface DbgPrint (that's how the visible "(DbgPrint)" [BOOT]/[INIT] lines appear). Using
	// OutputDebugStringA here made every [THROW] invisible in the log.
	DbgPrint("[THROW] %s:%d -- guest throw (no-op on target!)\n", f, line);
}
#else
inline void cbj_guest_throw_trace(const char*, int) {}   // host build (converter self-tests): no-op
#endif
#define CBJ_GUEST_THROW() ::cbj_guest_throw_trace(__FILE__, __LINE__)

// Java's (int) and (long) of a float or double SATURATE -- NaN gives 0, out of range gives the nearest
// limit -- where C++'s are undefined (x86 gives 0x80000000). The converter writes every (int)x and
// (long long)x of an expression as these; any other operand converts as the C++ cast would.
// CBJ-BUGFIX float-int-cast-saturate: MathHelper.sin(1000000F) indexed SIN_TABLE[(int)(x * 10430.378F)
// & 0xffff] with a C++-overflowed int, reading entry 0 where Java reads entry 65535.
template<class T> inline int cbjToInt(const T& v) { return (int)v; }
inline int cbjToInt(float v) {
	return v != v ? 0 : v >= 2147483647.0f ? 2147483647 : v <= -2147483648.0f ? (-2147483647 - 1) : (int)v;
}
inline int cbjToInt(double v) {
	return v != v ? 0 : v >= 2147483647.0 ? 2147483647 : v <= -2147483648.0 ? (-2147483647 - 1) : (int)v;
}
// Java's integer / and %: MIN_VALUE / -1 is MIN_VALUE and MIN_VALUE % -1 is 0, where x86 traps (T is int or long long; the
// converter names it: cbjDiv<int>(a, b)). A divisor of 0 stays C++'s.
template<class T> inline T cbjDiv(T a, T b) { return b == (T)-1 ? (T)(0 - (unsigned long long)a) : a / b; }
template<class T> inline T cbjRem(T a, T b) { return b == (T)-1 ? (T)0 : a % b; }
// ... and inside a try that catches it, a divisor of 0 throws Java's ArithmeticException (E, complete where it is used).
template<class E, class T> inline T cbjDivZ(T a, T b) { if (b == 0) throw new E(); return cbjDiv<T>(a, b); }
template<class E, class T> inline T cbjRemZ(T a, T b) { if (b == 0) throw new E(); return cbjRem<T>(a, b); }
template<class T> inline long long cbjToLong(const T& v) { return (long long)v; }
inline long long cbjToLong(float v) {
	return v != v ? 0 : v >= 9223372036854775807.0f ? 9223372036854775807LL
	     : v <= -9223372036854775808.0f ? (-9223372036854775807LL - 1) : (long long)v;
}
inline long long cbjToLong(double v) {
	return v != v ? 0 : v >= 9223372036854775807.0 ? 9223372036854775807LL
	     : v <= -9223372036854775808.0 ? (-9223372036854775807LL - 1) : (long long)v;
}

// java.lang.Math.random(): pseudo-random double in [0, 1)
inline double javaMathRandom() { return (double)rand() / ((double)RAND_MAX + 1.0); }
// java.lang.Math.signum(x)
template<class T> inline T javaMathSignum(T v) { return v > 0 ? (T)1 : (v < 0 ? (T)-1 : (T)0); }
// java.lang.Math.sqrt(x): ALWAYS double, like Java. A bare `sqrt(floatExpr)` picks MSVC's float overload,
// so `atan2(Math.sqrt(f), d)` would be an ambiguous atan2(float, double) (C2668). The double parameter
// forces the promotion at the call. CBJ-BUGFIX sqrt-double-precision.
inline double javaMathSqrt(double v) { return sqrt(v); }
// java.lang.Math.round(x): round-half-up to an integer (int for float, long long for double)
inline int javaMathRound(float v) { return (int)floorf(v + 0.5F); }
inline long long javaMathRound(double v) { return (long long)floor(v + 0.5); }

// numeric parse helper (C++98-portable; avoids C99 strtoll on the real MSVC target)
template<class T> inline T _javart_parse(const std::string& s) {
	T v = T(); std::istringstream is(s); is >> v; return v;
}

// Java `>>>` (unsigned/logical right shift). C++ `>>` on a signed value is arithmetic (sign-extends),
// so we shift the value reinterpreted as unsigned. Overloaded for the two integer widths Java uses.
inline int cbjUshr(int v, int n) { return (int)((unsigned int)v >> n); }
inline long long cbjUshr(long long v, int n) { return (long long)((unsigned long long)v >> n); }

// Java string concatenation builder. Java's `"x" + n + obj` mixes a String with any
// type; C++ can't `+` a string literal with an int/float/object. The converter rewrites
// such a chain to `(JCat() + "x" + n + obj)`: each `+` appends the operand, and the
// result converts to JavaString/std::string in the surrounding value context.
// NOTE: accumulates into a std::string (NOT an ostringstream member) so JCat is COPYABLE --
// it gets passed by value through the variadic `(...)` runtime/exception stubs
// (`throw new IOException((JCat()+...))`), where an ostringstream member's private copy ctor
// would be a hard error.
struct JCat {
	std::string _s;
	template<class T> JCat& operator+(const T& v) { std::ostringstream o; o << v; _s += o.str(); return *this; }
	JCat& operator+(double v) { _s += cbjNumberText(v, false); return *this; }      // as Java prints a double
	JCat& operator+(signed char v) { std::ostringstream o; o << (int)v; _s += o.str(); return *this; }  // a byte: its number
	JCat& operator+(float v) { _s += cbjNumberText(v, true); return *this; }        // ... and a float
	JCat& operator+(bool v) { _s += (v ? "true" : "false"); return *this; }   // Java prints true/false
	JCat& operator+(const char* v) { if (v) _s += v; return *this; }
	JCat& operator+(const std::string& v) { _s += v; return *this; }
	JCat& operator+(const JCat& v) { _s += v._s; return *this; }   // a nested concatenation (it converts to both JavaString and JObject)
	operator JavaString() const { return JavaString(_s); }   // also reaches std::string (its base)
	int hashCode() const { return JavaString(_s).hashCode(); }   // ("" + x).hashCode()
	// Java lets you keep calling String methods on a concatenation result, e.g.
	// `("" + name).trim()`. trim() drops leading/trailing chars <= ' ' (Java semantics).
	JavaString trim() const {
		std::string::size_type a = 0, b = _s.size();
		while (a < b && (unsigned char)_s[a] <= ' ') ++a;
		while (b > a && (unsigned char)_s[b - 1] <= ' ') --b;
		return JavaString(_s.substr(a, b - a));
	}
	int length() const { return (int)_s.size(); }
};

// java.lang.StringBuilder / StringBuffer. Beta's decompiler emits explicit builders
// (`StringBuilder v = new StringBuilder(); v.append(a); v.append(b); ... v.toString()`) where
// Alpha used `+` concat. Every append() returns `this` (StringBuilder*) so both the inline
// chain `(new StringBuilder())->append(a)->append(b)->toString()` and the multi-statement form
// compile; the converter registers these return types (typemap.RUNTIME_MEMBER_ENV) so `.`->`->`
// resolves. Backed by std::string; append streams any operand via ostringstream (like JCat).
struct StringBuilder {
	std::string _s;
	StringBuilder() {}
	StringBuilder(int /*capacity*/) {}
	StringBuilder(const JavaString& s) : _s(s) {}
	template<class T> StringBuilder* append(const T& v) { std::ostringstream o; o << v; _s += o.str(); return this; }
	StringBuilder* append(double v) { _s += cbjNumberText(v, false); return this; }
	StringBuilder* append(signed char v) { std::ostringstream o; o << (int)v; _s += o.str(); return this; }
	StringBuilder* append(float v) { _s += cbjNumberText(v, true); return this; }
	StringBuilder* append(bool v) { _s += (v ? "true" : "false"); return this; }   // Java prints true/false
	StringBuilder* append(char v) { _s += v; return this; }
	StringBuilder* append(const char* v) { if (v) _s += v; return this; }
	StringBuilder* append(const std::string& v) { _s += v; return this; }
	JavaString toString() const { return JavaString(_s); }
	int length() const { return (int)_s.size(); }
	char charAt(int i) const { return (i >= 0 && i < (int)_s.size()) ? _s[i] : '\0'; }
	StringBuilder* deleteCharAt(int i) { if (i >= 0 && i < (int)_s.size()) _s.erase(i, 1); return this; }
	StringBuilder* delete_(int a, int b) { if (a >= 0 && b <= (int)_s.size() && a <= b) _s.erase(a, b - a); return this; }  // delete(start,end)
	StringBuilder* insert(int i, const std::string& v) { if (i >= 0 && i <= (int)_s.size()) _s.insert(i, v); return this; }
	StringBuilder* reverse() { for (int a = 0, b = (int)_s.size() - 1; a < b; ++a, --b) { char t = _s[a]; _s[a] = _s[b]; _s[b] = t; } return this; }
	void setLength(int n) { _s.resize(n >= 0 ? n : 0); }
	operator JavaString() const { return JavaString(_s); }   // also reaches std::string (its base)
};

// Java array aggregate `new T[]{a, b, c}` builder. C++03 has no array initializer-list for a
// heap array, so the converter rewrites it to `(JArrayInit<T>(), a, b, c)`: the comma operator
// appends each element and the result converts to JArray<T> in the value context.
template<class T> struct JArrayInit {
	std::vector<T> _v;
	JArrayInit& operator,(const T& x) { _v.push_back(x); return *this; }
	// `new String[]{"a", "b"}[i]`: an element of the array literal itself (Indev in-20100212's key names)
	const T& operator[](int i) const { return _v[(std::size_t)i]; }
	operator JArray<T>() const {
		JArray<T> r((int)_v.size());
		for (unsigned i = 0; i < _v.size(); ++i) r[(int)i] = _v[i];
		return r;
	}
};

// --- Java instanceof is IS-A, not exact-type. C++ typeid gives the EXACT dynamic type, so a plain
// `*ti == typeid(T)` makes `x instanceof Block` FALSE for every Block SUBCLASS (BlockOreStorage, ...) --
// which silently broke every recipe/entity/GUI instanceof. We can't dynamic_cast from the type-erased
// void*, so the converter registers each class's direct base(s)/interface(s) (cbjRegisterBase, emitted
// into cbj_initAll's RTTI prelude) and is<T>() walks that ancestry. Keyed by type_info::name() so it is
// stable across translation units. ---
inline std::map<std::string, std::vector<std::string> >& _cbjBases() {
	static std::map<std::string, std::vector<std::string> > m; return m;
}
inline void cbjRegisterBase(const char* cls, const char* base) { _cbjBases()[cls].push_back(base); }
inline bool _cbjIsA(const std::string& obj, const std::string& tgt) {
	if (obj == tgt) return true;
	std::map<std::string, std::vector<std::string> >::iterator it = _cbjBases().find(obj);
	if (it == _cbjBases().end()) return false;
	for (std::size_t k = 0; k < it->second.size(); ++k)
		if (_cbjIsA(it->second[k], tgt)) return true;
	return false;
}

// Boxed java.lang.Object element, ONLY for `Object[]` (Object[] -> JArray<JObject>). Java's mixed
// `new Object[]{"str", Character.valueOf('c'), block, item}` autoboxes primitives; C++ void* can't
// hold a char/String AND be RTTI-decoded, so JObject is a tagged box. Autoboxes from char/int/
// String/any pointer; converts back via casts; `instanceof Character/String/...` -> isXxx(). Scalar
// `Object` stays void* (opaque refs don't need this).
// --- Java value equality for objects. A HashMap/HashSet keyed by objects (Chunk's tile entities by
// ChunkPosition, a set of ChunkCoordIntPair) finds a key by its equals()/hashCode(), not by identity. The
// converter registers each class that defines them (cbjRegisterValue, emitted into cbj_rtti.cpp); JObject's
// equality and map order use them, and an unregistered class keeps Object's identity. FIXED BUG
// object-key-identity: Alpha's dungeon chest was never found again (getBlockTileEntity -> NULL, a crash). ---
struct JObject;
typedef bool (*cbjEqFn)(void* self, const JObject& other);
typedef int (*cbjHashFn)(void* self);
struct cbjValueOps { cbjEqFn eq; cbjHashFn hash; };
inline std::map<std::string, cbjValueOps>& _cbjValueOps() {
	static std::map<std::string, cbjValueOps> m; return m;
}
inline void cbjRegisterValue(const char* cls, cbjEqFn eq, cbjHashFn hash) {
	cbjValueOps ops = { eq, hash };
	_cbjValueOps()[cls] = ops;
}
inline const cbjValueOps* _cbjValueOfName(const std::string& cls) {
	std::map<std::string, cbjValueOps>::iterator v = _cbjValueOps().find(cls);
	if (v != _cbjValueOps().end()) return &v->second;
	std::map<std::string, std::vector<std::string> >::iterator b = _cbjBases().find(cls);
	if (b == _cbjBases().end()) return 0;
	for (std::size_t k = 0; k < b->second.size(); ++k)          // inherited from a base
		if (const cbjValueOps* o = _cbjValueOfName(b->second[k])) return o;
	return 0;
}
inline const cbjValueOps* _cbjValueOf(const std::type_info* ti) {   // read-only: safe from any thread
	if (!ti || _cbjValueOps().empty()) return 0;
	return _cbjValueOfName(ti->name());
}

// Comparable.compareTo on a boxed object: each class that defines compareTo registers it (cbj_rtti.cpp), so a generic
// `<T extends Comparable<T>>` erased to Object still orders program objects by their own compareTo (JObject::compareTo).
typedef int (*cbjCmpFn)(void* self, const JObject& other);
inline std::map<std::string, cbjCmpFn>& _cbjCompareOps() {
	static std::map<std::string, cbjCmpFn> m; return m;
}
inline void cbjRegisterCompare(const char* cls, cbjCmpFn cmp) { _cbjCompareOps()[cls] = cmp; }
inline cbjCmpFn _cbjCompareOfName(const std::string& cls) {
	std::map<std::string, cbjCmpFn>::iterator v = _cbjCompareOps().find(cls);
	if (v != _cbjCompareOps().end()) return v->second;
	std::map<std::string, std::vector<std::string> >::iterator b = _cbjBases().find(cls);
	if (b == _cbjBases().end()) return 0;
	for (std::size_t k = 0; k < b->second.size(); ++k)          // inherited from a base
		if (cbjCmpFn f = _cbjCompareOfName(b->second[k])) return f;
	return 0;
}

// Integer.valueOf(i): an int that remembers it is a boxed Integer. It is an int everywhere an int is wanted (an enum promotes to
// int: arithmetic, comparisons, int variables and parameters), but it boxes into a JObject as an Integer, 0 included -- a plain int
// 0 boxes to null (null is spelled NULL, an int 0). FIXED BUG integer-zero-null: Beta's DataWatcher maps Byte.class to
// Integer.valueOf(0); stored as null, every Byte watcher was "Unknown data type" and the first dropped item ended the game.
enum CbjBoxedInt { CBJ_BOXED_INT_MIN = (-2147483647 - 1), CBJ_BOXED_INT_MAX = 2147483647 };

struct JObject {
	int kind;                         // 0 null, 1 int, 2 char, 4 String, 5 ptr, 6 String[], 7 bool, 8 real
	long long i;
	double d;                         // for kind==8: the boxed float/double value (Float/Double)
	JavaString s;
	JArray<JavaString> sa;
	void* p;
	const std::type_info* ti;         // for kind==5: the boxed pointer's static type (for is<T>())
	JObject() : kind(0), i(0), d(0), p(0), ti(0) {}
	// A boxed primitive or String keeps its Java class in `ti` (the type its `.class` literal names: Byte is signed char, Integer
	// int, Character char, String JavaString), so `o.getClass()` is Byte.class, Integer.class ... and not null. FIXED BUG
	// box-getclass-null: Beta's DataWatcher.addObject looks every value's class up in a Byte/Short/Integer/Float/String table; with no
	// class it threw "Unknown data type" while the player was made and the game shut down. Every other use of `ti` is kind 5's.
	JObject(int v) : kind(v ? 1 : 0), i(v), d(0), p(0), ti(v ? &typeid(int) : 0) {}        // 0 == null (NULL is 0); else boxed int
	JObject(CbjBoxedInt v) : kind(1), i((int)v), d(0), p(0), ti(&typeid(int)) {}          // Integer.valueOf(v): a boxed Integer, 0 included
	JObject(long long v) : kind(v ? 1 : 0), i(v), d(0), p(0), ti(v ? &typeid(long long) : 0) {}  // boxed long
	JObject(long v) : kind(v ? 1 : 0), i(v), d(0), p(0), ti(v ? &typeid(int) : 0) {}
	JObject(unsigned int v) : kind(v ? 1 : 0), i(v), d(0), p(0), ti(v ? &typeid(int) : 0) {}
	JObject(unsigned long v) : kind(v ? 1 : 0), i(v), d(0), p(0), ti(v ? &typeid(int) : 0) {}
	JObject(unsigned long long v) : kind(v ? 1 : 0), i((long long)v), d(0), p(0), ti(v ? &typeid(long long) : 0) {}   // size_t on 64-bit
	// a boxed Byte / Short: never null, 0 included (NULL is an int 0, never a byte or a short)
	JObject(signed char v) : kind(1), i(v), d(0), p(0), ti(&typeid(signed char)) {}
	JObject(short v) : kind(1), i(v), d(0), p(0), ti(&typeid(short)) {}
	JObject(char v) : kind(2), i(v), d(0), p(0), ti(&typeid(char)) {}
	JObject(unsigned char v) : kind(2), i(v), d(0), p(0), ti(&typeid(char)) {}   // a Java char (boxed Character), not an int
	JObject(bool v) : kind(7), i(v ? 1 : 0), d(0), p(0), ti(&typeid(bool)) {}
	JObject(float v) : kind(8), i((long long)v), d(v), p(0), ti(&typeid(float)) {}   // boxed Float
	JObject(double v) : kind(8), i((long long)v), d(v), p(0), ti(&typeid(double)) {}  // boxed Double
	JObject(const char* v) : kind(v ? 4 : 0), i(0), d(0), s(v), p(0), ti(v ? &typeid(JavaString) : 0) {}
	JObject(const JavaString& v) : kind(v.isNull() ? 0 : 4), i(0), d(0), s(v), p(0), ti(v.isNull() ? 0 : &typeid(JavaString)) {}   // a null String boxes to null
	JObject(const std::string& v) : kind(4), i(0), d(0), s(v), p(0), ti(&typeid(JavaString)) {}   // text from a stream (readUTF): a String
	// box a string-concat builder as its String (a varargs `Object...` element is often a `"x" + n`
	// concat -> JCat; without this it needs two user conversions to reach JObject and silently degrades
	// to the built-in comma operator in the JArrayInit chain -- GuiConnectFailed(..., "..." + host)).
	JObject(const JCat& v) : kind(4), i(0), d(0), s(v._s), p(0), ti(&typeid(JavaString)) {}   // _s: JCat converts to both JavaString and std::string
	JObject(const JArray<JavaString>& v) : kind(6), i(0), d(0), sa(v), p(0), ti(0) {}
	// box a primitive/reference array (`Object o = intArray`, `map.put(k, int[])`) as a heap copy,
	// RTTI-tagged so `(int[])o` unboxes it. Non-String arrays only (String[] uses the kind-6 ctor above).
	template<class T> JObject(const JArray<T>& v) : kind(5), i(0), d(0), p(new JArray<T>(v)), ti(&typeid(JArray<T>)) {}
	// box a value-container Map the same way (`Object o = map` / a generics bridge returning Map as
	// Object, argo's JsonNodeSelectors). `(Map)o` unboxes via the operator below.
	template<class K, class V> JObject(const JMap<K, V>& m) : kind(m.isNull() ? 0 : 5), i(0), d(0), p(m.isNull() ? 0 : new JMap<K, V>(m)), ti(m.isNull() ? 0 : &typeid(JMap<K, V>)) {}
	// box a value-container List too (`Object o = list`, argo's element/array node selectors). `(List)o`
	// unboxes via the operator below.
	template<class T> JObject(const JList<T>& v) : kind(v.isNull() ? 0 : 5), i(0), d(0), p(v.isNull() ? 0 : new JList<T>(v)), ti(v.isNull() ? 0 : &typeid(JList<T>)) {}
	// A raw `void*` (opaque handle / a JList<void*> element): can't `typeid(*v)` a void*, so tag it with
	// typeid(void). Non-template -> beats the T* template below for void* args.
	JObject(void* v) : kind(v ? 5 : 0), i(0), d(0), p(v), ti(v ? &typeid(void) : 0) {}
	// Box a typed pointer with its DYNAMIC type (typeid(*v), not typeid(T)) so `o.is<Leaf>()` -- the
	// lowering of `o instanceof Leaf` -- matches the runtime class even when the static box type was a
	// base (a raw List<Entity> element tested `instanceof EntityPainting`). Guarded: typeid(*v) needs v != 0.
	template<class T> JObject(T* v) : kind(v ? 5 : 0), i(0), d(0), p((void*)v), ti(v ? &typeid(*v) : 0) {}
	// Java instanceof:
	bool isCharacter() const { return kind == 2; }
	bool isString() const { return kind == 4; }
	bool isInteger() const { return kind == 1; }
	bool isBoolean() const { return kind == 7; }
	bool isStringArray() const { return kind == 6; }
	// instanceof <Class>: exact dynamic-type match OR is-a via the converter-registered ancestry.
	template<class T> bool is() const {
		return kind == 5 && ti && (*ti == typeid(T) || _cbjIsA(ti->name(), typeid(T).name()));
	}
	// named extractors (Java unbox: ((Integer)o).intValue(), ((Character)o).charValue(), ...). Integral
	// kinds read `i`; Float/Double read `d`. Each round-trips the primitive it was boxed from.
	char charValue() const { return (char)i; }
	signed char byteValue() const { return (signed char)i; }
	short shortValue() const { return (short)i; }
	int intValue() const { return (int)i; }
	long long longValue() const { return i; }
	float floatValue() const { return kind == 8 ? (float)d : (float)i; }
	double doubleValue() const { return kind == 8 ? d : (double)i; }
	bool booleanValue() const { return i != 0; }
	JavaString str() const { return s; }
	JArray<JavaString> strArray() const { return sa; }
	template<class T> T* as() const { return (T*)p; }
	// Object.equals(...): compare by boxed value / pointer identity (Java Object.equals default).
	bool equals(const JObject& o) const {
		if (kind == 5 && p && o.kind == 5 && o.p && p != o.p)        // the object's own equals(), if it has one
			if (const cbjValueOps* v = _cbjValueOf(ti)) return v->eq(p, o);
		return kind == o.kind && i == o.i && p == o.p && (kind != 4 || s == o.s);
	}
	bool equals(const JavaString& o) const { return kind == 4 && s == o; }

	// Comparable.compareTo on a boxed value, as each boxed class defines it: String and Character by their chars' difference,
	// Integer / Long / Boolean / Double as -1, 0 or 1; an object by its own registered compareTo.
	int compareTo(const JObject& o) const {
		if (kind == 4) return s.compareTo(o.s);
		if (kind == 2) return (int)(i - o.i);
		if (kind == 8 || o.kind == 8) { double a = doubleValue(), b = o.doubleValue(); return a < b ? -1 : (a > b ? 1 : 0); }
		if (kind == 5 && p && ti)
			if (cbjCmpFn f = _cbjCompareOfName(ti->name())) return f(p, o);
		return i < o.i ? -1 : (i > o.i ? 1 : 0);
	}
	template<class T> bool equals(T* q) const { return kind == 5 && p == (void*)q; }
	// null compare (Object x == null -> x == 0, since NULL is 0). operator==(int) is an exact
	// match for the int 0, so it wins over the operator int() user-conversion path -> no ambiguity
	// (verified on g++ -std=c++03: == 0 with both present compiles without warning).
	bool operator==(int v) const { return v == 0 && (kind == 0 || (kind == 5 && p == 0)); }
	bool operator!=(int v) const { return !(*this == v); }
	// value equality (Object.equals default) -- lets JList<JObject>::indexOf/contains/remove(value)
	// (std::find) work now that raw lists hold JObject (boxed primitives + pointers), like raw maps.
	bool operator==(const JObject& o) const { return equals(o); }
	bool operator!=(const JObject& o) const { return !equals(o); }
	// map-key order. CBJ-BUGFIX jobject-string-key: MUST branch on kind and order String keys by their
	// VALUE (s). The old `p < o.p || (p==o.p && i<o.i)` ignored `s`, and every boxed String has p==0 &&
	// i==0 -> ALL string keys compared EQUAL -> collapsed into ONE std::map bucket. That silently
	// corrupted every String-keyed JMap: RenderEngine.textureMap (getTexture returned a wrong/stale id
	// -> tiled-mojang menu background + white buttons + Lock2DSurface overflow when an FX bound a small
	// texture's id), StringTranslate (i18n), NBTTagCompound tag maps (save/load). std::map orders by
	// operator< ONLY, so a correct equals() alone is moot.
	bool operator<(const JObject& o) const {
		if (kind != o.kind) return kind < o.kind;
		if (kind == 4) return s < o.s;             // String / boxed char array: order by value
		if (kind == 5 && p && o.p && p != o.p) {   // objects with equals()/hashCode(): by hash, equal ones as one
			const cbjValueOps* a = _cbjValueOf(ti);
			const cbjValueOps* b = _cbjValueOf(o.ti);
			if (a || b) {
				int ha = a ? a->hash(p) : (int)(std::size_t)p, hb = b ? b->hash(o.p) : (int)(std::size_t)o.p;
				if (ha != hb) return ha < hb;
				if (a && a->eq(p, o)) return false;
				return p < o.p;
			}
		}
		if (p != o.p) return p < o.p;              // ptr identity (kind 5) / null
		return i < o.i;                            // int/char/bool/real: boxed scalar
	}
	// conversion operators used by converter-emitted casts: (int)x, (char)x, (String)x, (Block*)x,
	// void* interop. NOTE: no operator bool() -- it would make `if(x)` ambiguous with operator int().
	operator int() const { return (int)i; }
	operator char() const { return (char)i; }
	operator unsigned char() const { return (unsigned char)i; }   // a Java char (unsigned): MSVC found int/char ambiguous
	template<class T> operator T*() const { return (T*)p; }
};

// unbox a String: `(String)o`, `String s = o` -> the boxed string (empty if o didn't box one).
inline JavaString::JavaString(const JObject& o) : std::string(o.s), _null(o.kind == 0) {}   // (String)null is null
// A String[] is boxed in its own slot (kind 6, `sa`), so `(String[])o` reads it from there; any other array type has none.
// FIXED BUG string-array-unbox: `(String[])o` came back empty, so every crafting recipe whose shape is a String[] (Indev's
// tools, weapons and armour: 45 of its 64) was 0 x 0 and never matched.
template<class T> inline void cbjUnboxStringArray(JArray<T>&, const JArray<JavaString>&) {}
inline void cbjUnboxStringArray(JArray<JavaString>& out, const JArray<JavaString>& boxed) { out = boxed; }
// unbox a boxed array: `(int[])o` -> the stored JArray (empty if o didn't box a JArray<T>).
template<class T> JArray<T>::JArray(const JObject& o) : _buf(0), length(0) {
	if (o.kind == 6) cbjUnboxStringArray(*this, o.sa);
	else if (o.kind == 5 && o.p && o.ti && *o.ti == typeid(JArray<T>)) *this = *(const JArray<T>*)o.p;
}
// unbox a boxed Map: `(Map)o` -> the stored JMap (empty if o didn't box a JMap<K,V>).
template<class K, class V> JMap<K, V>::JMap(const JObject& o) : _null(o.kind == 0) {   // (Map)null is null
	if (o.kind == 5 && o.p && o.ti && *o.ti == typeid(JMap<K, V>)) *this = *(const JMap<K, V>*)o.p;
}
// `(List)o`, `(Map)o`, `(Set)o` as Java means it: the collection o refers to -- the boxed one itself (a JObject
// keeps a boxed collection on the heap), so `((List)map.get(k)).add(x)` adds to the map's list, not to a copy.
// A null or other box gives a null collection. FIXED BUG boxed-collection-copy: Game's SoundPool added
// every sound to a temporary list, so the pool stayed empty and the game was silent.
template<class C> C& cbjUnboxRef(const JObject& o) {
	if (o.kind == 5 && o.p && o.ti && *o.ti == typeid(C)) return *(C*)o.p;
	static C none;
	none = C(0LL);
	return none;
}
// unbox a boxed List: `(List)o` -> the stored JList (empty if o didn't box a JList<T>).
template<class T> JList<T>::JList(const JObject& o) : _null(o.kind == 0) {   // (List)null is null
	if (o.kind == 5 && o.p && o.ti && *o.ti == typeid(JList<T>)) *this = *(const JList<T>*)o.p;
}

// java.util.Iterator DEFINITION (forward-declared in JIterator.h). Elements are JObject so a
// JList<JObject> iterates as JObject, not a void* that drops the box tag; next() returns a JObject that
// converts back to the element via JObject's operators. Elements are COPIED in (source may mutate
// mid-iteration; Java would throw ConcurrentModificationException). Defined here, after JObject, because
// JObject depends on the containers that include JIterator.h.
struct Iterator {
	std::vector<JObject> _v; unsigned _i;
	Iterator() : _i(0) {}
	bool hasNext() const { return _i < _v.size(); }
	JObject next() { return _i < _v.size() ? _v[_i++] : JObject(); }
	void remove() {}                                     // no-op (source already snapshotted)
};
// list/set .iterator()  (each element boxed into a JObject)
template<class C> inline Iterator* cbjIter(const C& c) {
	Iterator* it = new Iterator();
	for (typename C::const_iterator i = c.begin(); i != c.end(); ++i) it->_v.push_back(JObject(*i));
	return it;
}
// map.values().iterator()  /  map.keySet().iterator()
template<class M> inline Iterator* cbjValues(const M& m) {
	Iterator* it = new Iterator();
	for (typename M::const_iterator i = m.begin(); i != m.end(); ++i) it->_v.push_back(JObject(i->second));
	return it;
}
template<class M> inline Iterator* cbjKeys(const M& m) {
	Iterator* it = new Iterator();
	for (typename M::const_iterator i = m.begin(); i != m.end(); ++i) it->_v.push_back(JObject(i->first));
	return it;
}

// Java reference-identity `this == o` inside equals(Object o), where o is a nullable Object param -> a
// JObject (value or pointer) boxing the argument. cbjIdentEq compares the receiver pointer to the boxed
// pointer (true iff o boxes `this`) -- exactly Java's `==`. A free operator== can't do this (both sides
// are pointers, and an overloaded operator needs a class-type parameter -> C2803), so the converter
// rewrites `this == <Object var>` to this call. (argo's J_JsonArray/J_JsonObject/... equals shortcut.)
template<class T> inline bool cbjIdentEq(const T* a, const JObject& b) { return b.kind == 5 && b.p == (const void*)a; }
template<class T> inline bool cbjIdentEq(const T* a, const JObject* b) { return b != 0 && b->kind == 5 && b->p == (const void*)a; }
// `a == b` of two boxes (an Integer kept boxed because it is compared with null, against a plain int that boxes here): objects by
// identity, boxed values by value -- the fast path decompiled code puts before equals() (MCHashEntry.equals).
inline bool cbjIdentEq(const JObject& a, const JObject& b) {
	if (a.kind == 5 || b.kind == 5) return a.kind == b.kind && a.p == b.p;
	return a.kind == b.kind && a.i == b.i && a.d == b.d && (a.kind != 4 || a.s == b.s);
}

// Stream a JObject (Java String-concatenation of an Object calls its toString()). Without this the
// implicit conversions (operator int / operator T*) make `ostream << JObject` AMBIGUOUS, which breaks
// `JCat() + someObject`. We print the boxed primitive/string; other kinds get a stable placeholder.
inline std::ostream& operator<<(std::ostream& o, const JObject& j) {
	switch (j.kind) {
		case 1: return o << j.i;
		case 2: return o << (char)j.i;
		case 4: return o << j.s;
		case 7: return o << (j.i ? "true" : "false");
		case 8: return o << cbjNumberText(j.d, false);
		case 0: return o << "null";
		default: return o << "[object]";
	}
}

// java.lang.System
namespace System {
	struct _PrintStream {
		template<class T> void println(const T&) {}
		void println() {}
		template<class T> void print(const T&) {}
	};
	static _PrintStream out;
	static _PrintStream err;
	// REAL millisecond clock. time(0)*1000 had ONE-SECOND resolution, which broke everything timed:
	// currentTimeMillis()%1000 was always 0 (menu splash never pulsed) and the game Timer drives ticks
	// off this, so runTick/handleInput/animation fired in once-per-second bursts (unresponsive input).
	// GetTickCount() is monotonic ms since boot (wraps at ~49 days -- irrelevant for a session).
	inline long long currentTimeMillis() { return (long long)GetTickCount(); }
	inline long long nanoTime() {
		LARGE_INTEGER f, c; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&c);
		long long s = c.QuadPart / f.QuadPart, r = c.QuadPart % f.QuadPart;   // overflow-safe ns
		return s * 1000000000LL + (r * 1000000000LL) / f.QuadPart;
	}
	inline void gc() { cbjCollect(); }                 // a collection now, where the platform has a collector (JArray.h)
	inline void exit(int) {}
	inline JavaString getProperty(const std::string&) { return JavaString(); }
	inline JavaString getProperty(const std::string&, const std::string& def) { return JavaString(def); }
	inline JavaString getenv(const std::string&) { return JavaString(); }
	template<class S, class D> inline void arraycopy(S src, int sp, D dst, int dp, int len) {
		for (int i = 0; i < len; ++i) dst[dp + i] = src[sp + i];
	}
}

// java.lang.Integer / Long / Double / Float / Character (boxed types map to primitives)
namespace Integer {
	const int MAX_VALUE = 2147483647;
	const int MIN_VALUE = (-2147483647 - 1);
	inline int parseInt(const std::string& s) { return _javart_parse<int>(s); }
	inline int parseInt(const std::string& s, int) { return _javart_parse<int>(s); }
	inline CbjBoxedInt valueOf(int v) { return (CbjBoxedInt)v; }   // boxes as an Integer, 0 included (see CbjBoxedInt)
	inline int valueOf(const std::string& s) { return _javart_parse<int>(s); }
	inline std::string toString(int v) { std::ostringstream o; o << v; return o.str(); }
	inline std::string toString(int v, int) { std::ostringstream o; o << v; return o.str(); }  // radix ignored (stub)
	inline std::string toBinaryString(int) { return std::string(); }
	inline std::string toHexString(int) { return std::string(); }
	inline int hashCode(int v) { return v; }
}
// java.util.Objects: null-safe equals and hashCode (what a record's equals and hashCode call).
namespace Objects {
	inline int hashCode(const JavaString& s) { return s.isNull() ? 0 : s.hashCode(); }
	template<class T> inline int hashCode(T* p) { return p ? p->hashCode() : 0; }
	inline bool equals(const JavaString& a, const JavaString& b) { return a.isNull() ? b.isNull() : !b.isNull() && a == b; }
	template<class T> inline bool equals(T* a, T* b) { return a == b || (a != 0 && b != 0 && a->equals(b)); }
}
namespace Long {
	const long long MAX_VALUE = 9223372036854775807LL;
	const long long MIN_VALUE = (-9223372036854775807LL - 1LL);
	inline long long parseLong(const std::string& s) { return _javart_parse<long long>(s); }
	inline long long valueOf(long long v) { return v; }
	inline std::string toString(long long v) { std::ostringstream o; o << v; return o.str(); }
}
namespace Double {
	const double MAX_VALUE = 1.7976931348623157e308;
	const double MIN_VALUE = 4.9e-324;
	inline double parseDouble(const std::string& s) { return _javart_parse<double>(s); }
	inline double valueOf(double v) { return v; }
	inline bool isNaN(double v) { return v != v; }
	inline bool isInfinite(double v) { return v != 0.0 && v * 2.0 == v; }   // only +/-inf: x*2==x (NaN fails, 0 excluded)
	inline std::string toString(double v) { return cbjNumberText(v, false); }
}
// java.lang.String STATIC methods (String.valueOf / String.format). The String TYPE maps to
// JavaString; this namespace holds only the statics, accessed as String::valueOf(...) (no clash).
namespace String {
	template<class T> inline JavaString valueOf(const T& v) { std::ostringstream o; o << v; return JavaString(o.str()); }
	inline JavaString valueOf(double v) { return JavaString(cbjNumberText(v, false)); }
	inline JavaString valueOf(signed char v) { std::ostringstream o; o << (int)v; return JavaString(o.str()); }
	inline JavaString valueOf(float v) { return JavaString(cbjNumberText(v, true)); }
	template<class A> inline JavaString valueOf(const A& a, int, int) { std::ostringstream o; o << a; return JavaString(o.str()); }  // String.valueOf(char[], off, len) (stub)
	inline JavaString valueOf(const JArray<unsigned char>& a, int off, int n) {   // String.valueOf(char[], off, len)
		std::string s; for (int i = 0; i < n; ++i) s += (char)a[off + i]; return JavaString(s);
	}
	inline JavaString valueOf(const JArray<unsigned char>& a) { return valueOf(a, 0, a.length); }   // String.valueOf(char[])
	inline JavaString valueOf(unsigned char c) { return JavaString(std::string(1, (char)c)); }   // String.valueOf(char)
	inline JavaString valueOf(bool v) { return JavaString(v ? "true" : "false"); }
	inline JavaString valueOf(const char* v) { return JavaString(v ? v : ""); }
	inline JavaString valueOf(const std::string& v) { return JavaString(v); }
	// String.join(sep, parts): the parts with sep between them, a null part "null"
	inline JavaString join(const std::string& sep, const JArray<JavaString>& parts) {
		std::string s;
		for (int i = 0; i < parts.length; ++i) { if (i) s += sep; s += parts[i].isNull() ? std::string("null") : (const std::string&)parts[i]; }
		return JavaString(s);
	}
	inline JavaString join(const std::string& sep, const JList<JavaString>& parts) {
		std::string s;
		for (int i = 0; i < parts.size(); ++i) { if (i) s += sep; s += parts.get(i).isNull() ? std::string("null") : (const std::string&)parts.get(i); }
		return JavaString(s);
	}
	// java.util.Formatter's common forms: %[index$][flags][width][.precision]conversion with s S d x X o f e E g c b n %, flags - 0 + space
	// (',' read and ignored). FIXED BUG format-noop: String.format returned the pattern itself -- Beta's achievement hint read
	// "Press '%1$s' to open your inventory.". C++03, so the Xbox 360 build takes it as well.
	inline std::string cbjFormatPad(const std::string& body, int width, bool left, bool zero) {
		if (width <= 0 || (int)body.size() >= width) return body;
		const std::string fill((std::size_t)(width - (int)body.size()), zero ? '0' : ' ');
		if (left) return body + std::string(fill.size(), ' ');
		if (zero && !body.empty() && (body[0] == '-' || body[0] == '+')) return body.substr(0, 1) + fill + body.substr(1);
		return fill + body;
	}
	inline std::string cbjFormatText(const JObject& o) {
		char buf[64];
		switch (o.kind) {
			case 0: return "null";
			case 1: sprintf(buf, "%lld", o.i); return buf;
			case 2: return std::string(1, (char)o.i);
			case 4: return o.s;
			case 7: return o.i ? "true" : "false";
			case 8: { std::ostringstream os; os << o.d; return os.str(); }
			default: return o.p ? "Object" : "null";
		}
	}
	inline JavaString format(const JavaString& fmt, const JArray<JObject>& args) {
		std::string out;
		int next = 0;
		for (std::size_t k = 0; k < fmt.size(); ++k) {
			if (fmt[k] != '%' || k + 1 >= fmt.size()) { out += fmt[k]; continue; }
			std::size_t j = k + 1;
			int index = -1, width = 0, precision = -1;
			std::size_t digits = j;
			while (digits < fmt.size() && fmt[digits] >= '0' && fmt[digits] <= '9') ++digits;
			if (digits > j && digits < fmt.size() && fmt[digits] == '$') { index = atoi(fmt.substr(j, digits - j).c_str()) - 1; j = digits + 1; }
			bool left = false, zero = false, plus = false, space = false;
			for (; j < fmt.size(); ++j) {
				if (fmt[j] == '-') left = true; else if (fmt[j] == '0') zero = true; else if (fmt[j] == '+') plus = true;
				else if (fmt[j] == ' ') space = true; else if (fmt[j] != ',' && fmt[j] != '#') break;
			}
			while (j < fmt.size() && fmt[j] >= '0' && fmt[j] <= '9') width = width * 10 + (fmt[j++] - '0');
			if (j < fmt.size() && fmt[j] == '.') { precision = 0; ++j; while (j < fmt.size() && fmt[j] >= '0' && fmt[j] <= '9') precision = precision * 10 + (fmt[j++] - '0'); }
			if (j >= fmt.size()) { out += fmt.substr(k); break; }
			const char conv = fmt[j];
			k = j;
			if (conv == '%') { out += '%'; continue; }
			if (conv == 'n') { out += '\n'; continue; }
			const int at = index >= 0 ? index : next++;
			const JObject arg = at >= 0 && at < args.length ? args[at] : JObject();
			std::string body;
			char buf[512];
			switch (conv) {
				case 'd': sprintf(buf, plus ? "%+lld" : (space ? "% lld" : "%lld"), (long long)(arg.kind == 8 ? (long long)arg.d : arg.i)); body = buf; break;
				case 'x': case 'X': case 'o': {
					const char f[] = {'%', 'l', 'l', conv, 0};
					sprintf(buf, f, (unsigned long long)(arg.kind == 8 ? (long long)arg.d : arg.i)); body = buf; break;
				}
				case 'f': case 'e': case 'E': case 'g': case 'G': {
					const char f[] = {'%', '.', '*', conv, 0};
					sprintf(buf, f, precision < 0 ? 6 : precision, arg.kind == 8 ? arg.d : (double)arg.i);
					body = (plus && buf[0] != '-' ? "+" : "") + std::string(buf); break;
				}
				case 'c': body = std::string(1, (char)arg.i); break;
				case 'b': case 'B': body = arg.kind == 0 ? "false" : (arg.kind == 7 ? (arg.i ? "true" : "false") : "true"); break;
				case 'S': { body = cbjFormatText(arg); for (std::size_t q = 0; q < body.size(); ++q) body[q] = (char)toupper((unsigned char)body[q]); break; }
				default: body = cbjFormatText(arg); break;   // s and anything else
			}
			if ((conv == 's' || conv == 'S') && precision >= 0 && (int)body.size() > precision) body = body.substr(0, (std::size_t)precision);
			out += cbjFormatPad(body, width, left, zero && conv != 's' && conv != 'S');
		}
		return JavaString(out);
	}
	inline JavaString format(const JavaString& fmt, const JArrayInit<JObject>& args) { return format(fmt, (JArray<JObject>)args); }   // format(f, new Object[]{...})
	inline JavaString format(const JavaString& fmt) { return format(fmt, JArray<JObject>(0)); }
	template<class A> inline JavaString format(const JavaString& fmt, const A& a) {
		JArray<JObject> v(1); v[0] = JObject(a); return format(fmt, v);
	}
	template<class A, class B> inline JavaString format(const JavaString& fmt, const A& a, const B& b) {
		JArray<JObject> v(2); v[0] = JObject(a); v[1] = JObject(b); return format(fmt, v);
	}
	template<class A, class B, class C> inline JavaString format(const JavaString& fmt, const A& a, const B& b, const C& c) {
		JArray<JObject> v(3); v[0] = JObject(a); v[1] = JObject(b); v[2] = JObject(c); return format(fmt, v);
	}
}
namespace Float {
	const float MAX_VALUE = 3.402823466e+38f;   // FLT_MAX (3.4028235e38f rounds ABOVE it -> MSVC C2177)
	const float MIN_VALUE = 1.4e-45f;
	const float POSITIVE_INFINITY = 3.4e38f;
	const float NEGATIVE_INFINITY = -3.4e38f;
	inline float parseFloat(const std::string& s) { return _javart_parse<float>(s); }
	inline float valueOf(float v) { return v; }
	inline std::string toString(float v) { return cbjNumberText(v, true); }
	inline bool isNaN(float v) { return v != v; }
	inline int floatToRawIntBits(float v) { union { float f; int i; } u; u.f = v; return u.i; }
	inline float intBitsToFloat(int v) { union { float f; int i; } u; u.i = v; return u.f; }
}
namespace Character {
	const char MIN_VALUE = 0;
	const char MAX_VALUE = (char)0xFFFF;
	inline char valueOf(char c) { return c; }
	inline bool isDigit(char c) { return c >= '0' && c <= '9'; }
	inline bool isLetter(char c) { return (c>='a'&&c<='z') || (c>='A'&&c<='Z'); }
	inline bool isLetterOrDigit(char c) { return isLetter(c) || isDigit(c); }
	inline bool isWhitespace(char c) { return c==' '||c=='\t'||c=='\n'||c=='\r'; }
	inline char toLowerCase(char c) { return (c>='A'&&c<='Z') ? (char)(c+32) : c; }
	inline char toUpperCase(char c) { return (c>='a'&&c<='z') ? (char)(c-32) : c; }
	inline int getNumericValue(char c) { return (c>='0'&&c<='9') ? (c-'0') : -1; }
}
namespace Short {
	const short MAX_VALUE = 32767;
	const short MIN_VALUE = (short)-32768;
	inline short parseShort(const std::string& s) { return _javart_parse<short>(s); }
	inline short valueOf(short v) { return v; }
	inline std::string toString(short v) { std::ostringstream o; o << v; return o.str(); }
}
namespace Byte {
	const signed char MAX_VALUE = 127;
	const signed char MIN_VALUE = (signed char)-128;
	inline signed char parseByte(const std::string& s) { return _javart_parse<signed char>(s); }
	inline signed char valueOf(signed char v) { return v; }
}
namespace Boolean {
	// NOTE: no TRUE/FALSE constants -- TRUE/FALSE are #defined as macros by the Windows/Xbox 360
	// headers (xtl.h: `#define TRUE 1`), so `const bool TRUE = true;` becomes `const bool 1 = ...`
	// -> C2059/C2143 in every TU. Java Boolean.TRUE/FALSE (rare) should lower to the bool literals.
	inline bool parseBoolean(const std::string& s) { return s == "true"; }
	inline bool valueOf(bool v) { return v; }
	inline std::string toString(bool v) { return v ? "true" : "false"; }
}

// java.util.Arrays (stubs: length isn't recoverable generically here)
// An array element as Arrays.toString writes it: numbers as Java prints them, a char as itself, null as "null".
inline std::string cbjItemText(int v) { std::ostringstream o; o << v; return o.str(); }
inline std::string cbjItemText(short v) { std::ostringstream o; o << v; return o.str(); }
inline std::string cbjItemText(signed char v) { std::ostringstream o; o << (int)v; return o.str(); }
inline std::string cbjItemText(long long v) { std::ostringstream o; o << v; return o.str(); }
inline std::string cbjItemText(unsigned char v) { return std::string(1, (char)v); }
inline std::string cbjItemText(bool v) { return v ? "true" : "false"; }
inline std::string cbjItemText(float v) { return cbjNumberText(v, true); }
inline std::string cbjItemText(double v) { return cbjNumberText(v, false); }
inline std::string cbjItemText(const JavaString& v) { return v.isNull() ? std::string("null") : (const std::string&)v; }

// java.util.Arrays. On an array (a JArray) these do what Java's do; the generic forms below them stay for what is no array here
// (a sort of objects, whose order is their compareTo, is one of them).
namespace Arrays {
	template<class T, class V> inline void fill(JArray<T> a, V v) { for (int i = 0; i < a.length; ++i) a[i] = (T)v; }
	template<class T, class V> inline void fill(JArray<T> a, int from, int to, V v) { for (int i = from; i < to && i < a.length; ++i) a[i] = (T)v; }
	// Arrays.copyOf(a, n): a new array of n elements, the first min(n, a.length) a's, the rest each type's default
	template<class T> inline JArray<T> copyOf(const JArray<T>& a, int n) {
		JArray<T> r(n);
		for (int i = 0; i < n && i < a.length; ++i) r[i] = a[i];
		return r;
	}
	template<class T> inline JArray<T> copyOfRange(const JArray<T>& a, int from, int to) {
		JArray<T> r(to - from);
		for (int i = from; i < to && i < a.length; ++i) r[i - from] = a[i];
		return r;
	}
	// a primitive array sorts ascending (an object array's order is its elements' compareTo: the generic form)
#define CBJ_ARRAYS_SORT(T) 	inline void sort(JArray<T> a) { std::sort(a.data(), a.data() + a.length); } 	inline void sort(JArray<T> a, int from, int to) { std::sort(a.data() + from, a.data() + to); }
	CBJ_ARRAYS_SORT(int) CBJ_ARRAYS_SORT(short) CBJ_ARRAYS_SORT(signed char) CBJ_ARRAYS_SORT(unsigned char)
	CBJ_ARRAYS_SORT(long long) CBJ_ARRAYS_SORT(float) CBJ_ARRAYS_SORT(double)
#undef CBJ_ARRAYS_SORT
	// Arrays.toString(a): "[1, 2, 3]", a null array "null"
	template<class T> inline JavaString toString(const JArray<T>& a) {
		if (a.data() == 0) return JavaString("null");
		std::string s = "[";
		for (int i = 0; i < a.length; ++i) { if (i) s += ", "; s += cbjItemText(a[i]); }
		return JavaString(s + "]");
	}
	template<class A, class V> inline void fill(A, V) {}
	template<class A, class V> inline void fill(A, int, int, V) {}
	template<class A> inline void sort(A) {}
	template<class A, class C> inline void sort(A, C) {}
	template<class A> inline std::string toString(const A&) { return std::string(); }   // debug only
	template<class A> inline JList<void* > asList(const A&) { return JList<void* >(); }  // stub: empty (elements not recoverable)
}

// A dereference where Java would throw NullPointerException and a catch is waiting for it: the
// translator wraps the receiver (cbjNN<NullPointerException>(p)->f), so C++ throws Java's exception
// to that catch instead of crashing. E is complete where it is used (the .cpp includes it).
template<class E, class T> inline T* cbjNN(T* p) { if (!p) throw new E(); return p; }
// An object of the program's as Java prints it: its toString(), or "null".
template<class T> inline JavaString cbjStr(T* p) { return p ? JavaString(p->toString()) : JavaString("null"); }
// An element where Java would throw ArrayIndexOutOfBoundsException and a catch is waiting for it (E): checked, and thrown.
template<class E, class T> inline T& cbjAt(const JArray<T>& a, int i) {
	if (i < 0 || i >= a.length) throw new E();
	return const_cast<JArray<T>&>(a)[i];
}

#endif // JAVART_H
