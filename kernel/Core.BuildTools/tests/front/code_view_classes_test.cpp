// Classes, enumerations and inner blocks in CodeView 4 (build/front/code_view_classes.cpp, module.cpp): the lists of members as Visual C++ 2.0 (32 bits) and 1.52c (16 bits) write them.
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <string>
#include <string_view>
#include <vector>

#include "build/own_compiler.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"
#include "core/testing_work.hpp"

namespace {

using cb::build::tools::Bits;
using Bytes = std::vector<std::uint8_t>;

unsigned word(const Bytes& b, std::size_t at) { return b.at(at) | static_cast<unsigned>(b.at(at + 1)) << 8; }
std::string name(const Bytes& b, std::size_t at) { return std::string(b.begin() + static_cast<std::ptrdiff_t>(at) + 1, b.begin() + static_cast<std::ptrdiff_t>(at) + 1 + b.at(at)); }

// The records of an object, of its types or its symbols: section .debug$T or .debug$S of COFF, or the data of segment $$TYPES or $$SYMBOLS in OMF.
enum class Kind : std::uint8_t { Types, Symbols };
std::vector<Bytes> records_of(const std::string& source, Bits bits, Kind kind) {
    const auto path = cb::testing::work_path("front-code-view-classes");
    std::filesystem::create_directories(path);
    cb::fs::write_text(path / "a.cpp", source);
    const auto made = cb::build::tools::compile_c(bits, {"/c", "/nologo", "/Z7", "/Od", "a.cpp"}, path);
    CB_CHECK_EQ(made.exit_code == 0 ? std::string() : made.out, std::string());
    const std::string text = cb::fs::read_text(path / "a.obj");
    const Bytes object(text.begin(), text.end());
    Bytes all;
    if (bits == Bits::ThirtyTwo) {
        for (std::size_t i = 0; i < word(object, 2); ++i) {
            const std::size_t section = 20 + 40 * i;
            if (std::string(object.begin() + static_cast<std::ptrdiff_t>(section), object.begin() + static_cast<std::ptrdiff_t>(section) + 8) != (kind == Kind::Types ? ".debug$T" : ".debug$S")) continue;
            const std::size_t size = word(object, section + 16) + (std::size_t{word(object, section + 18)} << 16), at = word(object, section + 20) + (std::size_t{word(object, section + 22)} << 16);
            all.assign(object.begin() + static_cast<std::ptrdiff_t>(at), object.begin() + static_cast<std::ptrdiff_t>(at + size));
        }
    } else {
        std::vector<std::string> names{""}, segments{""};
        for (std::size_t at = 0; at + 3 < object.size(); at += 3 + word(object, at + 1)) {
            const std::size_t end = at + 2 + word(object, at + 1);
            if (object[at] == 0x96)
                for (std::size_t n = at + 3; n < end; n += 1 + object[n]) names.push_back(name(object, n));
            // (an odd kind has numbers of four bytes: these two segments have them)
            const std::size_t wide = object[at] & 1 ? 2 : 0;
            if ((object[at] & 0xFE) == 0x98) segments.push_back(names.at(object.at(at + 6 + wide)));
            if ((object[at] & 0xFE) == 0xA0 && segments.at(object.at(at + 3)) == (kind == Kind::Types ? "$$TYPES" : "$$SYMBOLS")) all.insert(all.end(), object.begin() + static_cast<std::ptrdiff_t>(at + 6 + wide), object.begin() + static_cast<std::ptrdiff_t>(end));
        }
    }
    std::vector<Bytes> out;
    for (std::size_t at = 4; at + 2 < all.size(); at += 2 + word(all, at)) out.emplace_back(all.begin() + static_cast<std::ptrdiff_t>(at) + 2, all.begin() + static_cast<std::ptrdiff_t>(at) + 2 + word(all, at));
    return out;
}
std::vector<Bytes> types_of(const std::string& source, Bits bits) { return records_of(source, bits, Kind::Types); }

// A class in words: its marks, how much it counts, and its members in their order.
std::string class_in_words(const std::vector<Bytes>& types, std::string_view wanted) {
    const auto type = [&](unsigned number) -> const Bytes& { return types.at(number - 0x1000); };
    const auto adjust = [&](unsigned function) { return word(type(function), 14); };
    for (const Bytes& r : types) {
        const unsigned kind = word(r, 0);
        const std::size_t name_at = kind == 7 ? 10 : 14;
        if ((kind != 4 && kind != 5 && kind != 7) || name(r, name_at) != wanted) continue;
        std::string out = kind == 7 ? std::format("enum {} of {:x}, {}:", word(r, 2), word(r, 4), word(r, 8)) : std::format("{} {}:", word(r, 2), word(r, 6));
        const Bytes& f = type(word(r, kind == 7 ? 6 : 4));
        for (std::size_t at = 2; at < f.size();) {
            if (f[at] >= 0xF0) {
                at += f[at] & 0xF;
                continue;
            }
            std::size_t n = 0;
            switch (word(f, at)) {
            case 0x400: out += std::format(" base+{}", word(f, at + 6)); at += 8; continue;
            case 0x401: out += std::format(" virtual{}", word(f, at + 10)); at += 12; continue;
            case 0x402: out += std::format(" further{}", word(f, at + 10)); at += 12; continue;
            case 0x40A: out += " table"; at += 4; continue;
            case 0x403: {
                const bool is_byte = word(f, at + 4) == 0x8000;
                n = at + (is_byte ? 7 : 6);
                out += std::format(" {}={}", name(f, n), is_byte ? int(static_cast<std::int8_t>(f.at(at + 6))) : int(word(f, at + 4)));
                break;
            }
            case 0x406: n = at + 8; out += std::format(" {}+{}", name(f, n), word(f, at + 6)); break;
            case 0x407: n = at + 6; out += " static " + name(f, n); break;
            case 0x409: n = at + 4; out += " type " + name(f, n); break;
            case 0x408: {
                n = at + 6;
                out += " " + name(f, n) + "(";
                const Bytes& list = type(word(f, at + 4));
                for (std::size_t i = 2; i + 4 <= list.size();) {
                    const unsigned how = word(list, i);
                    out += std::format("{}{:x}", i == 2 ? "" : ",", how);
                    if (const unsigned moved = adjust(word(list, i + 2)); moved != 0) out += std::format("-{}", moved);
                    i += 4;
                    if ((how >> 2 & 7) == 4) {
                        out += std::format("@{}", word(list, i));
                        i += 4;
                    }
                }
                out += ")";
                break;
            }
            default: return out + " ?";
            }
            at = n + 1 + f.at(n);
        }
        return out;
    }
    return "not there";
}

const std::string kSource = R"(enum Colour { Red, Green = 5, Blue = -2 };
class Base {
public:
    Base(int n);
    virtual ~Base();
    virtual int area(int a) const;
    int plain(char c);
    int plain(long l, long m);
    static int count(int x);
    static int total;
    enum Inner { One = 1, Two };
    struct Nest { int deep; Nest *next; };
    typedef long Number;
    Inner which;
    Number number;
protected:
    virtual void hidden();
private:
    int n_;
};
class Other { public: virtual void go(); int o; };
class Derived : public Base, private Other {
public:
    Derived();
    int area(int a) const;
    void go();
    virtual void fresh(double d);
    Derived &operator=(const Derived &);
    int operator[](int i);
    Colour colour;
};
class V : public virtual Base { public: V(); int v; };
struct A2 { virtual void two(); int b; };
struct A1 { virtual void one(); int a; };
struct A3 : A1, A2 { void two(); virtual void three() = 0; int c; };
Derived d; V *pv; A3 *pa; Colour c = Blue;
)";

}  // namespace

CB_TEST("front_code_view_classes.of_32_bits", [] {
    const std::vector<Bytes> t = types_of(kSource, Bits::ThirtyTwo);
    CB_CHECK_EQ(class_in_words(t, "Colour"), std::string("enum 3 of 74, 0: Red=0 Green=5 Blue=-2"));
    CB_CHECK_EQ(class_in_words(t, "Base::Inner"), std::string("enum 2 of 74, 8: One=1 Two=2"));
    CB_CHECK_EQ(class_in_words(t, "Base::Nest"), std::string("2 8: deep+0 next+4"));
    CB_CHECK_EQ(class_in_words(t, "Base"), std::string("17 6: table Base(3,3) ~Base(13@0) area(13@4) plain(3,3) count(b) static total type Inner type Nest type Number which+4 number+8 hidden(12@8) n_+12 operator=(3)"));
    CB_CHECK_EQ(class_in_words(t, "Derived"), std::string("11 6: base+0 base+16 Derived(3,3) area(7) go(7) fresh(13@12) operator=(3) operator[](3) colour+24 ~Derived(7)"));
    CB_CHECK_EQ(class_in_words(t, "V"), std::string("6 6: virtual1 V(3,3) v+4 operator=(3) ~V(7)"));
    CB_CHECK_EQ(class_in_words(t, "A3"), std::string("8 6: base+0 base+8 two(7-8) three(13-8@4) c+16 A3(3,3-8) operator=(3)"));
});

CB_TEST("front_code_view_classes.of_16_bits", [] {
    const std::vector<Bytes> t = types_of(kSource, Bits::Sixteen);
    CB_CHECK_EQ(class_in_words(t, "Inner"), std::string("enum 2 of 72, 8: One=1 Two=2"));
    CB_CHECK_EQ(class_in_words(t, "Base"), std::string("17 6: table Base(3,3) ~Base(13@0) area(13@2) plain(3,3) count(b) static total type Inner type Nest type Number which+2 number+4 hidden(12@4) n_+8 operator=(3)"));
    CB_CHECK_EQ(class_in_words(t, "V"), std::string("6 6: virtual1 V(3,3) v+2 operator=(3) ~V(7)"));
});

namespace {

// The functions of an object with their variables; { } is an inner block, or the word "outside" where its code is not in the block around it.
std::string blocks_in_words(const std::string& source, Bits bits) {
    struct Range {
        std::size_t begin, end;
    };
    const bool is_wide = bits == Bits::ThirtyTwo;
    const auto offset = [&](const Bytes& r, std::size_t at) { return is_wide ? word(r, at) + (std::size_t{word(r, at + 2)} << 16) : std::size_t{word(r, at)}; };
    std::string out;
    std::vector<Range> around;
    for (const Bytes& r : records_of(source, bits, Kind::Symbols)) {
        const unsigned kind = word(r, 0) & 0xFFu;
        const bool has_16_or_32 = (word(r, 0) >> 8) == (is_wide ? 2u : 1u);
        if (word(r, 0) == 6) {
            around.pop_back();
            out += "}";
        } else if (has_16_or_32 && (kind == 4 || kind == 5)) {
            around.push_back({0, offset(r, 14)});
            out += name(r, is_wide ? 35 : 27) + "{";
        } else if (has_16_or_32 && kind == 7) {
            const std::size_t begin = offset(r, is_wide ? 14 : 12), end = begin + offset(r, 10);
            out += begin >= around.back().begin && end <= around.back().end && begin < end ? "{" : "outside{";
            around.push_back({begin, end});
        } else if (has_16_or_32 && kind == 0) {
            out += name(r, is_wide ? 8 : 6) + " ";
        }
    }
    return out;
}

}  // namespace

CB_TEST("front_code_view_classes.inner_blocks", [] {
    const std::string source = "int g(int, int);\n"
                               "int f(int n)\n{\n    int s = 0;\n"
                               "    while (n--) { int k = g(n, 1); if (k > 3) { int z = g(k, s); s += z; } { s++; } }\n"
                               "    { int last = g(s, 2); s = last; }\n    return s;\n}\n";
    for (const Bits bits : {Bits::Sixteen, Bits::ThirtyTwo}) CB_CHECK_EQ(blocks_in_words(source, bits), std::string("f{n s {k {z }}{last }}"));
});
