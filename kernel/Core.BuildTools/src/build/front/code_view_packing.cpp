#include "build/front/code_view_packing.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <format>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <stdexcept>
#include <string_view>
#include <unordered_map>
#include <utility>

namespace cb::build::front {
namespace {

using Bytes = std::vector<std::uint8_t>;
using View = std::span<const std::uint8_t>;

// What is not known, or ends too early.
class Unpackable : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

std::uint32_t number(View from, std::size_t at, std::size_t size) {
    if (at > from.size() || size > from.size() - at) throw Unpackable("it ends too early");
    std::uint32_t out = 0;
    for (std::size_t i = 0; i < size; ++i) out |= std::uint32_t{from[at + i]} << 8 * i;
    return out;
}
std::uint16_t word(View from, std::size_t at) { return static_cast<std::uint16_t>(number(from, at, 2)); }
std::uint32_t dword(View from, std::size_t at) { return number(from, at, 4); }

void write(Bytes& to, std::size_t at, std::uint32_t value, std::size_t size) {
    for (std::size_t i = 0; i < size; ++i) to[at + i] = static_cast<std::uint8_t>(value >> 8 * i);
}
void add(Bytes& to, std::uint32_t value, std::size_t size) {
    to.resize(to.size() + size);
    write(to, to.size() - size, value, size);
}
void add(Bytes& to, View more) { to.insert(to.end(), more.begin(), more.end()); }
std::uint32_t size_of(const Bytes& b) { return static_cast<std::uint32_t>(b.size()); }

enum Section : std::uint16_t {
    kModule = 0x120, kTypes = 0x121, kPublics = 0x123, kSymbols = 0x124, kAlignedSymbols = 0x125, kLines = 0x127, kLibraries = 0x128, kGlobalSymbols = 0x129, kGlobalPublics = 0x12A, kGlobalTypes = 0x12B,
    kSegments = 0x12D, kSegmentNames = 0x12E, kPrecompiledTypes = 0x12F, kFiles = 0x133, kStaticSymbols = 0x134,
};
constexpr std::uint16_t kOfNoModule = 0xFFFF;
constexpr std::uint32_t kSignature = 1;     // of CodeView 4, before a module's types and symbols

enum Symbol : std::uint16_t {
    kCompiler = 0x1, kInRegister = 0x2, kConstant = 0x3, kTypeName = 0x4, kSearch = 0x5, kEnd = 0x6, kSkip = 0x7, kObjectName = 0x9, kEndOfArguments = 0xA, kReturn = 0xD, kThis = 0xE,
    kFrame16 = 0x100, kStatic16 = 0x101, kGlobal16 = 0x102, kPublic16 = 0x103, kStaticFunction16 = 0x104, kFunction16 = 0x105, kThunk16 = 0x106, kBlock16 = 0x107, kWith16 = 0x108, kLabel16 = 0x109,
    kModel16 = 0x10A, kTable16 = 0x10B, kOnRegister16 = 0x10C,
    kFrame32 = 0x200, kStatic32 = 0x201, kGlobal32 = 0x202, kPublic32 = 0x203, kStaticFunction32 = 0x204, kFunction32 = 0x205, kThunk32 = 0x206, kBlock32 = 0x207, kWith32 = 0x208, kLabel32 = 0x209,
    kModel32 = 0x20A, kTable32 = 0x20B, kOnRegister32 = 0x20C, kStaticOfThread = 0x20D, kGlobalOfThread = 0x20E,
    kFunctionThere = 0x400, kDataThere = 0x401, kAlign = 0x402,
};

// Records are a word with the length of what follows, a word with the kind, and the rest.
template <class What>
void for_each_record(View all, const What& what) {
    for (std::size_t at = 0; at + 2 <= all.size();) {
        const std::size_t length = word(all, at) + std::size_t{2};
        if (length < 4 || length > all.size() - at) throw Unpackable("a record is longer than its place");
        what(all.subspan(at, length));
        at += length;
    }
}

// ---- Types

constexpr std::uint32_t kFirstType = 0x1000;       // below: the simple ones, which need no record
constexpr std::uint32_t kMostTypes = 0xF000 - kFirstType;
constexpr std::uint16_t kPrecompiled = 0x13, kEndOfPrecompiled = 0x14;         // (they stand among the types, and are none)

// The length of a number in a record: a word, or a word that says how long the number behind it is.
std::size_t length_of_number(View r, std::size_t at) {
    const std::uint16_t first = word(r, at);
    if (first < 0x8000) return 2;
    static constexpr std::array<std::uint8_t, 16> kLengths = {1, 2, 2, 4, 4, 4, 8, 10, 16, 8, 8, 6, 8, 16, 20, 32};
    if (first == 0x8010) return std::size_t{4} + word(r, at + 2);
    if (first > 0x8010) throw Unpackable(std::format("a number of the kind {:X} is not known", first));
    return 2 + std::size_t{kLengths[first - 0x8000u]};
}
std::size_t length_of_name(View r, std::size_t at) { return 1 + std::size_t{number(r, at, 1)}; }

// Where a list of members, base classes, enumerators ... names types.
void find_types_of_members(View r, std::vector<std::size_t>& out) {
    constexpr std::uint8_t kPadding = 0xF0;
    constexpr std::uint16_t kIntroduced = 4, kPureIntroduced = 6;       // (a virtual function that no base class has: its place in the table follows)
    for (std::size_t at = 4; at < r.size();) {
        if (r[at] >= kPadding) {
            ++at;
            continue;
        }
        const std::uint16_t kind = word(r, at);
        at += 2;
        const auto type = [&](std::size_t behind) { out.push_back(at + behind); };
        switch (kind) {
        case 0x400:         // a base class
            type(0);
            at += 4;
            at += length_of_number(r, at);
            break;
        case 0x401: case 0x402:     // a virtual one, and its pointer
            type(0);
            type(2);
            at += 6;
            at += length_of_number(r, at);
            at += length_of_number(r, at);
            break;
        case 0x403:         // an enumerator
            at += 2;
            at += length_of_number(r, at);
            at += length_of_name(r, at);
            break;
        case 0x404: case 0x409:     // a friend function, a type in a class
            type(0);
            at += 2;
            at += length_of_name(r, at);
            break;
        case 0x405: case 0x40A: case 0x40B:     // where the list goes on, the pointer to the table of virtual functions, a friend class
            type(0);
            at += 2;
            break;
        case 0x406:         // a member
            type(0);
            at += 4;
            at += length_of_number(r, at);
            at += length_of_name(r, at);
            break;
        case 0x407: case 0x408:     // a static member; functions of one name
            type(kind == 0x407 ? 0 : 2);
            at += 4;
            at += length_of_name(r, at);
            break;
        case 0x40C: {       // a function that is alone with its name
            const unsigned property = word(r, at) >> 2 & 7;
            type(2);
            at += property == kIntroduced || property == kPureIntroduced ? 8 : 4;
            at += length_of_name(r, at);
            break;
        }
        case 0x40D:         // ... a pointer to a table that is not at the beginning
            type(0);
            at += 6;
            break;
        default: throw Unpackable(std::format("a member of the kind {:X} is not known", kind));
        }
    }
}

// Where in a type's record other types are named.
std::vector<std::size_t> types_in(View r) {
    std::vector<std::size_t> out;
    const auto all = [&](std::initializer_list<std::size_t> places) { out.assign(places); };
    const std::uint16_t kind = word(r, 2);
    switch (kind) {
    case 0x1: all({6}); break;                      // const, volatile
    case 0x2: {                                     // a pointer
        constexpr unsigned kBasedOnValue = 4, kBasedOnType = 9;
        all({6});
        const unsigned attributes = word(r, 4), how = attributes >> 5 & 7, on = attributes & 0x1F;
        if (how == 2 || how == 3) out.push_back(8);       // (to a member: of that class)
        else if (on >= kBasedOnValue && on <= kBasedOnType) throw Unpackable("a pointer based on a variable");
        break;
    }
    case 0x3: all({4, 6}); break;                   // an array
    case 0x4: case 0x5: all({6, 10, 12}); break;    // a class, a structure
    case 0x6: all({6}); break;                      // a union
    case 0x7: all({6, 8}); break;                   // an enum
    case 0x8: all({4, 10}); break;                  // a function
    case 0x9: all({4, 6, 8, 14}); break;            // a member function
    case 0xA: case 0xE: case kEndOfPrecompiled: break;          // the form of a table of virtual functions; a label
    case 0x201: case 0x205:                         // arguments, derived classes
        for (std::size_t i = 0; i < word(r, 4); ++i) out.push_back(6 + 2 * i);
        break;
    case 0x202: all({4}); break;                    // an argument with its default
    case 0x204: find_types_of_members(r, out); break;
    case 0x206: all({6}); break;                    // a bit field
    case 0x207:                                     // functions of one name
        for (std::size_t at = 4; at + 4 <= r.size();) {
            const unsigned property = word(r, at) >> 2 & 7;
            out.push_back(at + 2);
            at += property == 4 || property == 6 ? 8 : 4;
        }
        break;
    default: throw Unpackable(kind == 0x15 || kind == 0x16 ? "the types of an object file are in a file of its compiler (/Zi, /Yu): compile with /Z7" : std::format("a type of the kind {:X} is not known", kind));
    }
    for (const std::size_t at : out) static_cast<void>(word(r, at));
    return out;
}

class Types {
public:
    // A module's types. What the numbers of its own become: number - kFirstType.
    std::vector<std::uint16_t> take(View records) {
        std::vector<Type> own;
        for_each_record(records, [&](View r) {
            Type t;
            t.bytes.assign(r.begin(), r.end());
            for (std::size_t left = (4 - r.size() % 4) % 4; left != 0; --left) t.bytes.push_back(static_cast<std::uint8_t>(0xF0 + left));      // (all begin at a double word)
            write(t.bytes, 0, size_of(t.bytes) - 2, 2);
            for (const std::size_t at : types_in(r)) {
                const std::uint16_t to = word(r, at);
                if (to < kFirstType) continue;
                t.places.push_back(at);
                t.to.push_back(to - kFirstType);
                write(t.bytes, at, 0xFFFF, 2);
            }
            own.push_back(std::move(t));
        });
        for (const Type& t : own)
            for (const std::uint32_t to : t.to)
                if (to >= own.size()) throw Unpackable("a type names one that is not there");
        give_marks(own);
        constexpr std::uint32_t kNone = ~std::uint32_t{0};
        std::vector<std::uint32_t> found(own.size(), kNone);
        for (std::uint32_t i = 0; i < own.size(); ++i) {
            if (found[i] != kNone) continue;
            const auto [from, end] = known_.equal_range(own[i].mark);
            for (auto k = from; k != end && found[i] == kNone; ++k) same(own, found, i, k->second);
        }
        const std::size_t before = all_.size();
        for (std::uint32_t i = 0; i < own.size(); ++i) {
            if (word(own[i].bytes, 2) == kEndOfPrecompiled) found[i] = 0;
            if (found[i] != kNone) continue;
            // (the module itself may have it twice; where types lead to each other in a circle that stays)
            found[i] = static_cast<std::uint32_t>(before + new_.size());
            new_.push_back(i);
        }
        if (before + new_.size() > kMostTypes) throw Unpackable("there are too many types");
        for (const std::uint32_t i : new_) {
            Type t = std::move(own[i]);
            for (std::uint32_t& to : t.to) to = found[to];
            known_.emplace(t.mark, static_cast<std::uint32_t>(all_.size()));
            all_.push_back(std::move(t));
        }
        new_.clear();
        std::vector<std::uint16_t> out;
        for (const std::uint32_t f : found) out.push_back(static_cast<std::uint16_t>(f + kFirstType));
        return out;
    }

    Bytes table() const {
        Bytes out;
        add(out, 1, 4);
        add(out, static_cast<std::uint32_t>(all_.size()), 4);
        std::uint32_t offset = 0;
        for (const Type& t : all_) {
            add(out, offset, 4);
            offset += size_of(t.bytes);
        }
        for (const Type& t : all_) {
            const std::size_t start = out.size();
            add(out, t.bytes);
            for (std::size_t i = 0; i < t.places.size(); ++i) write(out, start + t.places[i], t.to[i] + kFirstType, 2);
        }
        return out;
    }

private:
    struct Type {
        Bytes bytes;                        // with nothing where other types are named
        std::vector<std::size_t> places;    // there
        std::vector<std::uint32_t> to;      // by their place in the list
        std::uint64_t mark = 0;             // equal types have equal ones
    };

    static void give_marks(std::vector<Type>& types) {
        const auto mixed = [](std::uint64_t a, std::uint64_t b) { return (a ^ b) * 0x100000001B3u ^ (a >> 29); };
        std::vector<std::uint64_t> alone, now, next;
        for (const Type& t : types) {
            std::uint64_t h = 0xCBF29CE484222325u;
            for (const std::uint8_t b : t.bytes) h = mixed(h, b);
            alone.push_back(h);
        }
        now = next = alone;
        constexpr int kSteps = 6;           // (how far along the names it looks)
        for (int step = 0; step < kSteps; ++step) {
            for (std::size_t i = 0; i < types.size(); ++i) {
                std::uint64_t h = alone[i];
                for (const std::uint32_t to : types[i].to) h = mixed(h, now[to]);
                next[i] = h;
            }
            std::swap(now, next);
        }
        for (std::size_t i = 0; i < types.size(); ++i) types[i].mark = now[i];
    }

    // Is the module's type `mine` the known `other`, with all that the two lead to? Then all of it is found.
    void same(const std::vector<Type>& own, std::vector<std::uint32_t>& found, std::uint32_t mine, std::uint32_t other) const {
        constexpr std::uint32_t kNone = ~std::uint32_t{0};
        std::vector<std::uint32_t> tried;
        std::vector<std::pair<std::uint32_t, std::uint32_t>> open{{mine, other}};
        bool is_same = true;
        while (is_same && !open.empty()) {
            const auto [a, b] = open.back();
            open.pop_back();
            if (found[a] != kNone) {
                is_same = found[a] == b;
                continue;
            }
            const Type &x = own[a], &y = all_[b];
            is_same = x.mark == y.mark && x.bytes == y.bytes && x.places == y.places;
            found[a] = b;
            tried.push_back(a);
            for (std::size_t i = 0; is_same && i < x.to.size(); ++i) open.emplace_back(x.to[i], y.to[i]);
        }
        if (is_same) return;
        for (const std::uint32_t t : tried) found[t] = kNone;
    }

    std::vector<Type> all_;
    std::vector<std::uint32_t> new_;
    std::unordered_multimap<std::uint64_t, std::uint32_t> known_;
};

// ---- Symbols

// Where a symbol names its type, and its name begins; nothing: it has none.
struct Parts {
    std::vector<std::size_t> types;
    std::optional<std::size_t> name;
};
Parts parts_of(View r) {
    switch (word(r, 2)) {
    case kCompiler: case kSearch: case kEnd: case kSkip: case kObjectName: case kEndOfArguments: case kReturn: case kThis: case kModel16: case kModel32: case kThunk16: case kThunk32: case kBlock16:
    case kBlock32: case kWith16: case kWith32: case kLabel16: case kLabel32:
        return {};
    case kInRegister: return {{4}, 8};
    case kConstant: return {{4}, 6 + length_of_number(r, 6)};
    case kTypeName: return {{4}, 6};
    case kFrame16: return {{6}, 8};
    case kStatic16: case kGlobal16: case kPublic16: case kOnRegister16: return {{8}, 10};
    case kStaticFunction16: case kFunction16: return {{26}, 29};
    case kTable16: return {{8, 10}, {}};
    case kFrame32: return {{8}, 10};
    case kStatic32: case kGlobal32: case kPublic32: case kOnRegister32: case kStaticOfThread: case kGlobalOfThread: return {{10}, 12};
    case kStaticFunction32: case kFunction32: return {{34}, 37};
    case kTable32: return {{10, 12}, {}};
    default: throw Unpackable(std::format("a symbol of the kind {:X} is not known", word(r, 2)));
    }
}

struct Address {
    std::uint16_t segment = 0;
    std::uint32_t offset = 0;
};
std::optional<Address> address_of(View r) {
    switch (word(r, 2)) {
    case kStatic16: case kGlobal16: case kPublic16: return Address{word(r, 6), word(r, 4)};
    case kStatic32: case kGlobal32: case kPublic32: case kStaticOfThread: case kGlobalOfThread: return Address{word(r, 8), dword(r, 4)};
    case kStaticFunction16: case kFunction16: return Address{word(r, 24), word(r, 22)};
    case kStaticFunction32: case kFunction32: return Address{word(r, 32), dword(r, 28)};
    case kThunk16: return Address{word(r, 18), word(r, 16)};
    case kThunk32: return Address{word(r, 20), dword(r, 16)};
    default: return std::nullopt;
    }
}

// The number of a name in the tables: of its letters without their case, four at a time.
std::uint32_t mark_of(std::string_view name) {
    const auto letter = [&](std::size_t i) { return std::uint32_t{static_cast<std::uint8_t>(name[i])} & 0xDFu; };
    std::uint32_t end = 0, sum = 0;
    std::size_t size = name.size();
    for (; size % 4 != 0; --size) end = (end | letter(size - 1)) << 8;
    for (std::size_t i = 0; i < size; i += 4) {
        sum ^= letter(i) | letter(i + 1) << 8 | letter(i + 2) << 16 | letter(i + 3) << 24;
        sum = sum << 4 | sum >> 28;
    }
    return sum ^ end;
}

// Records one behind the other, each at a double word. In the tables of names none goes over the end of a page: a debugger reads them page by page.
class Records {
public:
    explicit Records(bool has_pages) : has_pages_(has_pages) {}
    std::uint32_t put(Bytes r) {
        r.resize((r.size() + 3) / 4 * 4);
        write(r, 0, size_of(r) - 2, 2);
        constexpr std::size_t kPage = 0x1000;
        constexpr std::size_t kEnd = 8;             // (so much stays free behind the last record of a page, as CVPACK has it)
        const std::size_t left = kPage - bytes_.size() % kPage;
        if (has_pages_ && r.size() + kEnd > left) filler(left, 0);
        const std::uint32_t at = size_of(bytes_);
        add(bytes_, r);
        return at;
    }
    void filler(std::size_t size, std::uint8_t with) {
        const std::size_t end = bytes_.size() + size;
        add(bytes_, static_cast<std::uint32_t>(size - 2), 2);
        add(bytes_, kAlign, 2);
        bytes_.resize(end, with);
    }
    Bytes& bytes() { return bytes_; }

private:
    bool has_pages_;
    Bytes bytes_;
};

// The names of all modules, with a table that finds them by name and one that finds them by address.
class Names {
public:
    void put(View r) {
        const std::size_t at = *parts_of(r).name;
        const std::size_t size = number(r, at, 1);
        if (r.size() - at <= size) throw Unpackable("a name is longer than its place");
        const std::string name(r.begin() + static_cast<std::ptrdiff_t>(at) + 1, r.begin() + static_cast<std::ptrdiff_t>(at + 1 + size));
        if (!seen_.insert(Bytes(r.begin(), r.begin() + static_cast<std::ptrdiff_t>(at + 1 + size))).second) return;
        put(Bytes(r.begin(), r.end()), name, address_of(r));
    }
    // A function or a variable that stays among the symbols of its module.
    void put_reference(std::uint16_t kind, std::string_view name, const std::optional<Address>& at, std::uint32_t place, std::uint16_t module) {
        Bytes r;
        add(r, 0, 2);
        add(r, kind, 2);
        add(r, mark_of(name), 4);
        add(r, place, 4);
        add(r, module, 2);
        put(std::move(r), name, at);
    }

    Bytes table(std::size_t segments) {
        if (by_name_.empty()) return Bytes(16);
        records_.filler(8, 0xFF);
        const std::uint32_t size = size_of(records_.bytes());
        // (each: how many lists; where each begins; how long each is; the lists)
        const auto lists = [](const std::vector<std::vector<Entry>>& all) {
            Bytes out;
            add(out, static_cast<std::uint32_t>(all.size()), 4);
            std::uint32_t start = 0;
            for (const auto& list : all) {
                add(out, start, 4);
                start += static_cast<std::uint32_t>(8 * list.size());
            }
            for (const auto& list : all) add(out, static_cast<std::uint32_t>(list.size()), 4);
            for (const auto& list : all)
                for (const Entry& e : list) {
                    add(out, e.place, 4);
                    add(out, e.key, 4);
                }
            return out;
        };
        constexpr std::size_t kFewest = 6, kInOne = 7;
        std::vector<std::vector<Entry>> names(std::max(kFewest, by_name_.size() / kInOne)), addresses(segments);
        for (const Entry& e : by_name_) names[e.key % names.size()].push_back(e);
        for (const auto& [segment, e] : by_address_)
            if (segment != 0 && segment <= segments) addresses[segment - 1u].push_back(e);
        for (auto& list : addresses) std::ranges::stable_sort(list, {}, &Entry::key);
        const Bytes first = lists(names), second = lists(addresses);
        Bytes out;
        constexpr std::uint32_t kNameTable = 10, kAddressTable = 12;        // (their forms, as LINK's)
        add(out, kNameTable, 2);
        add(out, kAddressTable, 2);
        for (const std::uint32_t n : {size, size_of(first), size_of(second)}) add(out, n, 4);
        add(out, records_.bytes());
        add(out, first);
        add(out, second);
        return out;
    }

private:
    struct Entry {
        std::uint32_t place = 0, key = 0;
    };
    void put(Bytes r, std::string_view name, const std::optional<Address>& at) {
        const std::uint32_t place = records_.put(std::move(r));
        by_name_.push_back({place, mark_of(name)});
        if (at) by_address_.push_back({at->segment, {place, at->offset}});
    }

    Records records_{true};
    std::set<Bytes> seen_;
    std::vector<Entry> by_name_;
    std::vector<std::pair<std::uint16_t, Entry>> by_address_;
};

// ---- All of it

class Packing {
public:
    explicit Packing(Bytes& program) : program_(program) {}

    std::string run() {
        constexpr std::size_t kTrailer = 8;
        const std::string_view all(reinterpret_cast<const char*>(program_.data()), program_.size());
        if (all.size() < 2 * kTrailer || all.substr(all.size() - kTrailer, 4) != "NB05") return {};
        const std::size_t size = dword(program_, program_.size() - 4);
        if (size > program_.size() || size < 2 * kTrailer) return "its information is not whole";
        start_ = program_.size() - size;
        try {
            read_directory();
            pack();
        } catch (const Unpackable& e) {
            return e.what();
        }
        const std::size_t before = start_;
        program_.resize(start_);
        add(program_, out_);
        tell_the_header(before, out_.size());
        return {};
    }

private:
    struct Entry {
        std::uint16_t kind = 0, module = 0;
        View bytes;
    };

    void read_directory() {
        const View info = View(program_).subspan(start_);
        const std::size_t at = dword(info, 4), header = word(info, at), entry = word(info, at + 2), count = dword(info, at + 4);
        if (at < 8 || header < 8 || entry < 12) throw Unpackable("its directory is not one");
        for (std::size_t i = 0; i < count; ++i) {
            const std::size_t e = at + header + i * entry, from = dword(info, e + 4), size = dword(info, e + 8);
            if (from > info.size() || size > info.size() - from) throw Unpackable("it ends too early");
            sections_.push_back({word(info, e), word(info, e + 2), info.subspan(from, size)});
        }
    }
    static View without_signature(View v) { return v.size() >= 4 && dword(v, 0) == kSignature ? v.subspan(4) : v; }

    void put(std::uint16_t kind, std::uint16_t module, View bytes) {
        out_.resize((out_.size() + 3) / 4 * 4);
        add(directory_, kind, 2);
        add(directory_, module, 2);
        add(directory_, size_of(out_), 4);
        add(directory_, static_cast<std::uint32_t>(bytes.size()), 4);
        add(out_, bytes);
    }

    void pack() {
        constexpr std::string_view kMark = "NB09";
        out_.assign(kMark.begin(), kMark.end());
        add(out_, 0, 4);
        std::map<std::uint16_t, std::vector<Entry>> modules;
        std::size_t segments = 0;
        for (const Entry& e : sections_) {
            if (e.kind == kModule) put(kModule, e.module, e.bytes);
            if (e.kind == kSegments) segments = word(e.bytes, 0);
            if (e.module != kOfNoModule) modules[e.module].push_back(e);
        }
        for (const Entry& e : sections_)
            if (e.kind == kPrecompiledTypes) keep_precompiled(without_signature(e.bytes));
        Names publics;
        for (const auto& [module, sections] : modules) {
            std::vector<std::uint16_t> types;
            for (const Entry& e : sections) {
                if (e.kind != kTypes && e.kind != kPrecompiledTypes) continue;
                if (!types.empty()) throw Unpackable("a module has its types in two places");
                types = types_.take(with_precompiled(without_signature(e.bytes)));
            }
            symbols_of(module, sections, types);
            for (const Entry& e : sections) {
                if (e.kind == kLines) {
                    put(kLines, module, e.bytes);
                    files_of(module, e.bytes);
                } else if (e.kind == kPublics) {
                    for_each_record(without_signature(e.bytes), [&](View r) { publics.put(r); });
                }
            }
        }
        put(kGlobalPublics, kOfNoModule, publics.table(segments));
        put(kGlobalSymbols, kOfNoModule, globals_.table(segments));
        put(kStaticSymbols, kOfNoModule, statics_.table(segments));
        const auto pass = [&](Section kind) {
            for (const Entry& e : sections_)
                if (e.kind == kind) return put(kind, kOfNoModule, e.bytes), true;
            return false;
        };
        if (!pass(kLibraries)) put(kLibraries, kOfNoModule, Bytes(1));
        put(kGlobalTypes, kOfNoModule, types_.table());
        pass(kSegments);
        pass(kSegmentNames);
        if (!files_.empty()) put(kFiles, kOfNoModule, files(modules));
        out_.resize((out_.size() + 3) / 4 * 4);
        write(out_, 4, size_of(out_), 4);
        constexpr std::uint32_t kHeader = 16, kEntry = 12;
        add(out_, kHeader, 2);
        add(out_, kEntry, 2);
        add(out_, size_of(directory_) / kEntry, 4);
        add(out_, 0, 4);
        add(out_, 0, 4);
        add(out_, directory_);
        out_.insert(out_.end(), kMark.begin(), kMark.end());
        add(out_, size_of(out_) + 4, 4);
    }

    // The module that made a precompiled header has its types, and ends them with a record that carries a mark (kEndOfPrecompiled). The modules that use
    // the header begin with a record that names the first number, how many there are, and the mark: there the types themselves go.
    void keep_precompiled(View types) {
        Bytes before;
        std::size_t count = 0;
        for_each_record(types, [&](View r) {
            if (word(r, 2) == kEndOfPrecompiled) precompiled_[dword(r, 4)] = {before, count};
            add(before, r);
            ++count;
        });
    }
    Bytes with_precompiled(View types) const {
        Bytes out;
        for_each_record(types, [&](View r) {
            if (word(r, 2) != kPrecompiled) return add(out, r);
            const auto its = precompiled_.find(dword(r, 8));
            if (!out.empty() || word(r, 4) != kFirstType) throw Unpackable("the types of a precompiled header are not at the beginning");
            if (its == precompiled_.end() || its->second.second != word(r, 6)) throw Unpackable("the types of a precompiled header are not there");
            add(out, its->second.first);
        });
        return out;
    }

    // A module's symbols: its functions with what is in them stay together; variables and names of types outside of them go to the names of the program.
    void symbols_of(std::uint16_t module, const std::vector<Entry>& sections, const std::vector<std::uint16_t>& types) {
        std::vector<Bytes> records;
        std::vector<std::uint16_t> code;            // the segments with functions, in their order
        int depth = 0, left_out = 0;                // (how deep it is in a function that is not in the program: another module has it as well)
        for (const Entry& e : sections) {
            if (e.kind != kSymbols) continue;
            for_each_record(without_signature(e.bytes), [&](View given) {
                const std::uint16_t kind = word(given, 2);
                if (kind == kSearch || kind == kSkip || kind == kAlign) return;
                if (const auto at = address_of(given); left_out != 0 || (depth == 0 && begins(kind) && at && at->segment == 0)) {
                    left_out += begins(kind) ? 1 : kind == kEnd ? -1 : 0;
                    return;
                }
                Bytes r(given.begin(), given.end());
                for (const std::size_t at : parts_of(r).types) {
                    const std::uint16_t type = word(r, at);
                    if (type >= kFirstType) write(r, at, type - kFirstType < types.size() ? types[type - kFirstType] : 0u, 2);
                }
                if (depth == 0 && (kind == kTypeName || kind == kConstant || kind == kGlobal16 || kind == kGlobal32 || kind == kGlobalOfThread)) return globals_.put(r);
                if (depth == 0 && begins(kind))
                    if (const auto at = address_of(r); at && std::ranges::find(code, at->segment) == code.end()) code.push_back(at->segment);
                depth += begins(kind) ? 1 : kind == kEnd ? -1 : 0;
                if (depth < 0) throw Unpackable("a block ends that did not begin");
                records.push_back(std::move(r));
            });
        }
        if (depth != 0 || left_out != 0) throw Unpackable("a block does not end");
        if (records.empty()) return;
        Records out(false);
        add(out.bytes(), kSignature, 4);
        std::map<std::uint16_t, std::uint32_t> last;        // where the next function of a segment is to be written
        for (const std::uint16_t segment : code) {
            Bytes search;
            add(search, 0, 2);
            add(search, kSearch, 2);
            add(search, 0, 4);
            add(search, segment, 2);
            last[segment] = out.put(std::move(search)) + 4;
        }
        std::vector<std::uint32_t> open;
        for (const Bytes& r : records) {
            const std::uint16_t kind = word(r, 2);
            const std::uint32_t place = out.put(r);
            const auto name = [&] { return name_in(r); };
            if (begins(kind)) {
                constexpr std::size_t kOuter = 4, kNext = 12;
                write(out.bytes(), place + kOuter, open.empty() ? 0 : open.back(), 4);
                if (const auto at = address_of(r); at && open.empty()) {
                    write(out.bytes(), last[at->segment], place, 4);
                    last[at->segment] = place + kNext;
                    write(out.bytes(), place + kNext, 0, 4);
                }
                if (kind == kFunction16 || kind == kFunction32) globals_.put_reference(kFunctionThere, name(), address_of(r), place, module);
                if (kind == kStaticFunction16 || kind == kStaticFunction32) statics_.put_reference(kFunctionThere, name(), address_of(r), place, module);
                open.push_back(place);
            } else if (kind == kEnd) {
                constexpr std::size_t kItsEnd = 8;
                write(out.bytes(), open.back() + kItsEnd, place, 4);
                open.pop_back();
            } else if (open.empty() && (kind == kStatic16 || kind == kStatic32 || kind == kStaticOfThread)) {
                statics_.put_reference(kDataThere, name(), address_of(r), place, module);
            }
        }
        put(kAlignedSymbols, module, out.bytes());
    }
    static bool begins(std::uint16_t kind) {
        return kind == kFunction16 || kind == kFunction32 || kind == kStaticFunction16 || kind == kStaticFunction32 || kind == kThunk16 || kind == kThunk32 || kind == kBlock16 || kind == kBlock32 || kind == kWith16 ||
               kind == kWith32;
    }
    static std::string name_in(View r) {
        const std::size_t at = *parts_of(r).name, size = number(r, at, 1);
        if (r.size() - at <= size) throw Unpackable("a name is longer than its place");
        return std::string(r.begin() + static_cast<std::ptrdiff_t>(at) + 1, r.begin() + static_cast<std::ptrdiff_t>(at + 1 + size));
    }

    // The sources that a module's lines name.
    void files_of(std::uint16_t module, View lines) {
        for (std::size_t i = 0; i < word(lines, 0); ++i) {
            const std::size_t file = dword(lines, 4 + 4 * i), name = file + 4 + std::size_t{12} * word(lines, file), size = number(lines, name, 1);
            if (size > lines.size() - name - 1) throw Unpackable("a name is longer than its place");
            files_[module].emplace_back(lines.begin() + static_cast<std::ptrdiff_t>(name), lines.begin() + static_cast<std::ptrdiff_t>(name + 1 + size));
        }
    }
    Bytes files(const std::map<std::uint16_t, std::vector<Entry>>& modules) const {
        const std::uint16_t count = modules.empty() ? std::uint16_t{0} : modules.rbegin()->first;
        Bytes starts, counts, places, names;
        std::map<Bytes, std::uint32_t> known;
        std::uint32_t all = 0;
        for (std::uint32_t module = 1; module <= count; ++module) {
            const auto its = files_.find(static_cast<std::uint16_t>(module));
            const std::size_t n = its == files_.end() ? 0 : its->second.size();
            add(starts, n == 0 ? 0 : all, 2);
            add(counts, static_cast<std::uint32_t>(n), 2);
            for (std::size_t i = 0; i < n; ++i) {
                const auto [at, is_new] = known.try_emplace(its->second[i], size_of(names));
                if (is_new) add(names, at->first);
                add(places, at->second, 4);
            }
            all += static_cast<std::uint32_t>(n);
        }
        Bytes out;
        add(out, count, 2);
        add(out, all, 2);
        for (const Bytes& b : {starts, counts, places, names}) add(out, b);
        return out;
    }

    // The header of a 32-bit program says how long the information is.
    void tell_the_header(std::size_t at, std::size_t size) {
        try {
            const View all(program_);
            if (word(all, 0) != 0x5A4D) return;
            const std::size_t header = dword(all, 0x3C);
            if (header + 4 > all.size() || dword(all, header) != 0x4550) return;
            constexpr std::size_t kOptional = 24, kDebugEntry = 96 + 6 * 8, kSectionSize = 40, kEntrySize = 28;
            constexpr std::uint32_t kCodeView = 2;
            const std::size_t sections = header + kOptional + word(all, header + 20);
            const std::uint32_t address = dword(all, header + kOptional + kDebugEntry), length = dword(all, header + kOptional + kDebugEntry + 4);
            for (std::size_t i = 0; i < word(all, header + 6); ++i) {
                const std::size_t s = sections + i * kSectionSize;
                const std::uint32_t from = dword(all, s + 12), its_size = dword(all, s + 16);
                if (address < from || address >= from + its_size) continue;
                const std::size_t table = address - from + dword(all, s + 20);
                for (std::size_t e = table; e + kEntrySize <= table + length; e += kEntrySize)
                    if (dword(all, e + 12) == kCodeView && dword(all, e + 24) == at) write(program_, e + 16, static_cast<std::uint32_t>(size), 4);
            }
        } catch (const Unpackable&) {
            // (a program of another kind)
        }
    }

    Bytes& program_;
    std::size_t start_ = 0;
    std::vector<Entry> sections_;
    Bytes out_, directory_;
    std::map<std::uint32_t, std::pair<Bytes, std::size_t>> precompiled_;        // by the mark: the records and how many they are
    Types types_;
    Names globals_, statics_;
    std::map<std::uint16_t, std::vector<Bytes>> files_;
};

}  // namespace

std::string pack_code_view(std::vector<std::uint8_t>& program) { return Packing(program).run(); }

}  // namespace cb::build::front
