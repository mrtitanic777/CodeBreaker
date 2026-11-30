#include "formats/language.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <format>
#include <map>
#include <set>

#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/text.hpp"

namespace cb::formats::language {

extern const char kEmbeddedSignatures[];   // language_embedded.cpp, generated from config/knowledge/language/signatures.txt

namespace {

// ---- containers --------------------------------------------------------------------------------------------------------------------------

enum Container : std::uint32_t {
    kPe = 1u << 0, kDotnet = 1u << 1, kNe = 1u << 2, kLe = 1u << 3, kMz = 1u << 4, kElf = 1u << 5, kMacho = 1u << 6, kClass = 1u << 7,
    kAr = 1u << 8, kXex = 1u << 9, kXbe = 1u << 10, kOther = 1u << 11, kAll = 0xFFFFu,
};

constexpr std::array<std::pair<std::string_view, std::uint32_t>, 11> kContainerNames = {{{"pe", kPe}, {"dotnet", kDotnet}, {"ne", kNe}, {"le", kLe},
                                                                                          {"mz", kMz}, {"elf", kElf}, {"macho", kMacho}, {"class", kClass},
                                                                                          {"ar", kAr}, {"xex", kXex}, {"xbe", kXbe}}};

std::uint32_t container_bit(std::string_view name) {
    for (const auto& [n, bit] : kContainerNames)
        if (n == name) return bit;
    return 0;
}

// ---- reading bytes, bounds-checked -------------------------------------------------------------------------------------------------------

struct Reader {
    ByteView b;
    std::uint32_t u8(std::size_t at) const { return at < b.size() ? b[at] : 0; }
    std::uint32_t u16(std::size_t at) const { return at + 2 <= b.size() ? static_cast<std::uint32_t>(b[at] | (b[at + 1] << 8)) : 0; }
    std::uint32_t u32(std::size_t at) const {
        return at + 4 <= b.size() ? static_cast<std::uint32_t>(b[at]) | static_cast<std::uint32_t>(b[at + 1]) << 8 | static_cast<std::uint32_t>(b[at + 2]) << 16 |
                                        static_cast<std::uint32_t>(b[at + 3]) << 24
                                  : 0;
    }
    std::uint64_t u64(std::size_t at) const { return u32(at) | static_cast<std::uint64_t>(u32(at + 4)) << 32; }
    std::uint32_t be32(std::size_t at) const {
        return at + 4 <= b.size() ? static_cast<std::uint32_t>(b[at]) << 24 | static_cast<std::uint32_t>(b[at + 1]) << 16 |
                                        static_cast<std::uint32_t>(b[at + 2]) << 8 | static_cast<std::uint32_t>(b[at + 3])
                                  : 0;
    }
    // A NUL-terminated string at `at`, at most `limit` bytes.
    std::string cstr(std::size_t at, std::size_t limit = 256) const {
        std::string s;
        while (at < b.size() && s.size() < limit && b[at] != 0) s.push_back(static_cast<char>(b[at++]));
        return s;
    }
    // A fixed-width name, NUL padded.
    std::string fixed(std::size_t at, std::size_t width) const {
        std::string s;
        for (std::size_t i = 0; i < width && at + i < b.size() && b[at + i] != 0; ++i) s.push_back(static_cast<char>(b[at + i]));
        return s;
    }
};

// What the container says: the names a rule of kind import / section asks about, the function names, and marks of the header itself.
struct Facts {
    std::uint32_t container = kOther;
    std::string container_name = "unknown";
    std::vector<std::string> imports;   // lower case
    std::vector<std::string> sections;
    std::vector<std::string> symbols;
    struct RichRecord {
        std::uint32_t product = 0, build = 0, count = 0;
    };
    std::vector<RichRecord> rich;          // the tool block Microsoft's linker leaves before the PE header (compiler product ids and builds)
    std::uint32_t rich_build = 0;          // the build of the linker's own record: the toolset that made the program's own objects
    std::vector<std::pair<std::string, std::string>> notes;   // (language, evidence) added by the header itself
};

constexpr std::size_t kMaxSymbols = 200000;

// ---- PE ---------------------------------------------------------------------------------------------------------------------------------------

struct PeSection {
    std::uint32_t rva = 0, vsize = 0, raw = 0, rawsize = 0;
};

// The "Rich" tool block: (product id, build, object count) per tool, XOR-masked with the key that follows "Rich". The compiler's C and C++
// front ends have product ids of their own (0x104 and 0x105 from Visual C++ 2015 on), so the block says how many objects were compiled as C
// and how many as C++. The records of the linker's build are the program's own objects; those of older builds are the libraries'.
void read_rich(const Reader& r, std::size_t header, Facts& f) {
    std::size_t rich_at = 0;
    for (std::size_t at = 0x80; at + 8 <= header && at + 8 <= r.b.size(); at += 4)
        if (r.u32(at) == 0x68636952) {   // "Rich"
            rich_at = at;
            break;
        }
    if (rich_at == 0) return;
    const std::uint32_t key = r.u32(rich_at + 4);
    std::size_t start = 0;
    for (std::size_t at = 0x40; at + 16 <= rich_at; at += 4)
        if ((r.u32(at) ^ key) == 0x536E6144) {   // "DanS"
            start = at;
            break;
        }
    if (start == 0) return;
    for (std::size_t at = start + 16; at + 8 <= rich_at && f.rich.size() < 256; at += 8) {
        const std::uint32_t id = r.u32(at) ^ key;
        f.rich.push_back({id >> 16, id & 0xFFFF, r.u32(at + 4) ^ key});
    }
    for (const Facts::RichRecord& rec : f.rich)
        if (rec.product == 0x102) f.rich_build = std::max(f.rich_build, rec.build);   // the linker
}

void read_pe(const Reader& r, std::size_t pe, Facts& f) {
    read_rich(r, pe, f);
    const std::uint32_t sections = r.u16(pe + 6);
    const std::uint32_t opt_size = r.u16(pe + 20);
    const std::size_t opt = pe + 24;
    const std::uint32_t magic = r.u16(opt);
    const bool plus = magic == 0x20B;
    const std::size_t dirs_at = opt + (plus ? 112 : 96);
    const std::uint32_t dir_count = r.u32(dirs_at - 4);
    const auto dir = [&](std::uint32_t i, std::uint32_t& rva, std::uint32_t& size) {
        rva = size = 0;
        if (i < dir_count && (i + 1) * 8 <= opt_size) {
            rva = r.u32(dirs_at + i * 8);
            size = r.u32(dirs_at + i * 8 + 4);
        }
    };
    std::vector<PeSection> map;
    const std::size_t table = opt + opt_size;
    for (std::uint32_t i = 0; i < sections && i < 96; ++i) {
        const std::size_t at = table + i * 40;
        if (at + 40 > r.b.size()) break;
        f.sections.push_back(r.fixed(at, 8));
        map.push_back({r.u32(at + 12), r.u32(at + 8), r.u32(at + 20), r.u32(at + 16)});
    }
    const auto offset_of = [&](std::uint32_t rva) -> std::size_t {
        for (const PeSection& s : map)
            if (rva >= s.rva && rva < s.rva + std::max(s.vsize, s.rawsize)) return static_cast<std::size_t>(s.raw) + (rva - s.rva);
        return rva < 0x400 ? rva : 0;
    };
    std::uint32_t rva = 0, size = 0;
    dir(14, rva, size);
    if (rva != 0) f.container = kDotnet, f.container_name = "dotnet";
    dir(1, rva, size);   // imports
    for (std::size_t d = rva ? offset_of(rva) : 0; d != 0 && f.imports.size() < 512; d += 20) {
        if (r.u32(d + 12) == 0 && r.u32(d) == 0) break;
        const std::size_t name = offset_of(r.u32(d + 12));
        if (name == 0) break;
        f.imports.push_back(text::lower(r.cstr(name)));
    }
    dir(13, rva, size);   // delay imports
    for (std::size_t d = rva ? offset_of(rva) : 0; d != 0 && f.imports.size() < 512; d += 32) {
        if (r.u32(d + 4) == 0) break;
        const std::size_t name = offset_of(r.u32(d + 4));
        if (name == 0) break;
        f.imports.push_back(text::lower(r.cstr(name)));
    }
    dir(0, rva, size);   // exports: the names are the program's own functions
    if (const std::size_t e = rva ? offset_of(rva) : 0; e != 0) {
        const std::uint32_t count = std::min<std::uint32_t>(r.u32(e + 24), 100000);
        const std::size_t names = offset_of(r.u32(e + 32));
        for (std::uint32_t i = 0; names != 0 && i < count && f.symbols.size() < kMaxSymbols; ++i) {
            const std::size_t n = offset_of(r.u32(names + i * 4));
            if (n != 0) f.symbols.push_back(r.cstr(n, 1024));
        }
    }
    // the COFF symbol table a linker may leave (MinGW and Go do): its short names are in place, long ones in the string table
    const std::uint32_t sym_ptr = r.u32(pe + 12), sym_count = r.u32(pe + 16);
    if (sym_ptr != 0 && sym_count != 0 && sym_count < 2000000 && static_cast<std::uint64_t>(sym_ptr) + sym_count * 18ull <= r.b.size()) {
        const std::size_t strings = sym_ptr + static_cast<std::size_t>(sym_count) * 18;
        for (std::uint32_t i = 0; i < sym_count && f.symbols.size() < kMaxSymbols; ++i) {
            const std::size_t at = sym_ptr + static_cast<std::size_t>(i) * 18;
            const std::uint32_t aux = r.u8(at + 17);
            if (r.u32(at) == 0) f.symbols.push_back(r.cstr(strings + r.u32(at + 4), 1024));
            else f.symbols.push_back(r.fixed(at, 8));
            i += aux;
        }
    }
}

// ---- NE: the module reference table ------------------------------------------------------------------------------------------------------------

void read_ne(const Reader& r, std::size_t ne, Facts& f) {
    const std::uint32_t count = r.u16(ne + 0x1E);
    const std::size_t refs = ne + r.u16(ne + 0x28), names = ne + r.u16(ne + 0x2A);
    for (std::uint32_t i = 0; i < count && i < 256; ++i) {
        const std::size_t at = names + r.u16(refs + i * 2);
        const std::uint32_t len = r.u8(at);
        std::string n;
        for (std::uint32_t k = 0; k < len && at + 1 + k < r.b.size(); ++k) n.push_back(static_cast<char>(r.u8(at + 1 + k)));
        f.imports.push_back(text::lower(n) + ".dll");
    }
}

// ---- ELF ---------------------------------------------------------------------------------------------------------------------------------------------

void read_elf(const Reader& r, Facts& f) {
    const bool is64 = r.u8(4) == 2;
    if (r.u8(5) != 1) return;   // big-endian ELF: the names are found by the string scan
    const std::uint64_t shoff = is64 ? r.u64(0x28) : r.u32(0x20);
    const std::uint32_t shentsize = r.u16(is64 ? 0x3A : 0x2E), shnum = r.u16(is64 ? 0x3C : 0x30), shstrndx = r.u16(is64 ? 0x3E : 0x32);
    if (shoff == 0 || shentsize < 40 || shnum == 0 || shoff + static_cast<std::uint64_t>(shnum) * shentsize > r.b.size()) return;
    struct Sh {
        std::uint32_t name = 0, type = 0, link = 0;
        std::uint64_t offset = 0, size = 0;
    };
    std::vector<Sh> sh(shnum);
    for (std::uint32_t i = 0; i < shnum; ++i) {
        const std::size_t at = static_cast<std::size_t>(shoff) + static_cast<std::size_t>(i) * shentsize;
        sh[i].name = r.u32(at);
        sh[i].type = r.u32(at + 4);
        sh[i].offset = is64 ? r.u64(at + 0x18) : r.u32(at + 0x10);
        sh[i].size = is64 ? r.u64(at + 0x20) : r.u32(at + 0x14);
        sh[i].link = r.u32(at + (is64 ? 0x28 : 0x18));
    }
    if (shstrndx < shnum)
        for (const Sh& s : sh) f.sections.push_back(r.cstr(static_cast<std::size_t>(sh[shstrndx].offset) + s.name, 64));
    for (const Sh& s : sh) {
        if ((s.type != 2 && s.type != 11) || s.link >= shnum) continue;   // SHT_SYMTAB, SHT_DYNSYM
        const std::size_t entry = is64 ? 24 : 16, strtab = static_cast<std::size_t>(sh[s.link].offset);
        const std::size_t n = static_cast<std::size_t>(std::min<std::uint64_t>(s.size / entry, kMaxSymbols));
        for (std::size_t i = 1; i < n && f.symbols.size() < kMaxSymbols; ++i) {
            const std::size_t at = static_cast<std::size_t>(s.offset) + i * entry;
            const std::uint32_t name = r.u32(at);
            const std::uint32_t shndx = r.u16(at + (is64 ? 6 : 14));
            const std::uint32_t info = r.u8(at + (is64 ? 4 : 12));
            if (name == 0 || (info & 0xF) > 2 || (info & 0xF) == 0) continue;   // functions and objects only
            if (shndx == 0) continue;   // undefined (an import)
            f.symbols.push_back(r.cstr(strtab + name, 1024));
        }
    }
}

// ---- Mach-O --------------------------------------------------------------------------------------------------------------------------------------------

void read_macho(const Reader& r, std::size_t base, Facts& f) {
    const std::uint32_t magic = r.u32(base);
    const bool is64 = magic == 0xFEEDFACF;
    std::size_t at = base + (is64 ? 32 : 28);
    const std::uint32_t ncmds = std::min<std::uint32_t>(r.u32(base + 16), 4096);
    for (std::uint32_t i = 0; i < ncmds; ++i) {
        const std::uint32_t cmd = r.u32(at), size = r.u32(at + 4);
        if (size < 8) break;
        if (cmd == 1 || cmd == 0x19) {   // LC_SEGMENT, LC_SEGMENT_64
            const std::size_t head = cmd == 1 ? 56 : 72, each = cmd == 1 ? 68 : 80;
            const std::uint32_t nsects = r.u32(at + head - 8);
            for (std::uint32_t k = 0; k < nsects && k < 256; ++k) f.sections.push_back(r.fixed(at + head + k * each, 16));
        } else if (cmd == 2) {   // LC_SYMTAB
            const std::size_t symoff = base + r.u32(at + 8), stroff = base + r.u32(at + 16);
            const std::uint32_t nsyms = std::min<std::uint32_t>(r.u32(at + 12), kMaxSymbols);
            const std::size_t entry = is64 ? 16 : 12;
            for (std::uint32_t k = 0; k < nsyms; ++k) {
                const std::size_t n = symoff + k * entry;
                const std::uint32_t type = r.u8(n + 4);
                if ((type & 0xE0) != 0 || (type & 0xE) != 0xE) continue;   // not a plain defined symbol
                f.symbols.push_back(r.cstr(stroff + r.u32(n), 1024));
            }
        }
        at += size;
    }
}

// ---- finding what the file is --------------------------------------------------------------------------------------------------------------------

Facts read_container(ByteView file) {
    Facts f;
    const Reader r{file};
    if (file.size() < 4) return f;
    if (file[0] == 'M' && file[1] == 'Z') {
        f.container = kMz;
        f.container_name = "mz";
        const std::uint32_t lfanew = r.u32(0x3C);
        if (file.size() > 0x40 && lfanew >= 0x40 && lfanew + 0x40 < file.size()) {
            if (file[lfanew] == 'P' && file[lfanew + 1] == 'E' && file[lfanew + 2] == 0) {
                f.container = kPe;
                f.container_name = "pe";
                read_pe(r, lfanew, f);
            } else if (file[lfanew] == 'N' && file[lfanew + 1] == 'E') {
                f.container = kNe;
                f.container_name = "ne";
                read_ne(r, lfanew, f);
            } else if (file[lfanew] == 'L' && (file[lfanew + 1] == 'E' || file[lfanew + 1] == 'X')) {
                f.container = kLe;
                f.container_name = "le";
            }
        }
        return f;
    }
    if (std::memcmp(file.data(), "\x7f" "ELF", 4) == 0) {
        f.container = kElf;
        f.container_name = "elf";
        read_elf(r, f);
        return f;
    }
    const std::uint32_t magic = r.u32(0);
    if (magic == 0xFEEDFACE || magic == 0xFEEDFACF) {
        f.container = kMacho;
        f.container_name = "macho";
        read_macho(r, 0, f);
        return f;
    }
    if (r.be32(0) == 0xCAFEBABE) {
        const std::uint32_t second = r.be32(4);
        if (second >= 45 && (second & 0xFFFF) < 100 && file.size() >= 10) {   // minor 0 .. major 45+: a class file
            f.container = kClass;
            f.container_name = "class";
            const std::uint32_t major = (file[6] << 8) | file[7], minor = (file[4] << 8) | file[5];
            f.notes.emplace_back("java", std::format("class file version {}.{} (Java {})", major, minor, major >= 49 ? std::format("{}", major - 44) : std::string(major == 45 ? "1.0/1.1" : major == 46 ? "1.2" : major == 47 ? "1.3" : "1.4")));
            return f;
        }
        // a universal (fat) Mach-O: its first slice stands for it
        f.container = kMacho;
        f.container_name = "macho";
        if (second >= 1 && second <= 30) {
            const std::uint32_t off = r.be32(16);
            if (off != 0 && off + 28 < file.size()) read_macho(r, off, f);
        }
        return f;
    }
    if (std::memcmp(file.data(), "!<arch>\n", file.size() >= 8 ? 8 : 0) == 0 && file.size() >= 8) {
        f.container = kAr;
        f.container_name = "ar";
        return f;
    }
    if (std::memcmp(file.data(), "XEX2", 4) == 0 || std::memcmp(file.data(), "XEX1", 4) == 0) {
        f.container = kXex;
        f.container_name = "xex";
        return f;
    }
    if (std::memcmp(file.data(), "XBEH", 4) == 0) {
        f.container = kXbe;
        f.container_name = "xbe";
        return f;
    }
    // a COFF object: a machine, a few sections, no optional header
    const std::uint32_t machine = r.u16(0), nsec = r.u16(2), opt = r.u16(16);
    if ((machine == 0x14C || machine == 0x8664 || machine == 0x1C0 || machine == 0xAA64) && nsec > 0 && nsec < 96 && opt == 0) {
        f.container = kPe;
        f.container_name = "coff";
        return f;
    }
    return f;
}

// ---- symbols: how one name says its language ---------------------------------------------------------------------------------------------------

struct Condition {
    char kind = '^';   // ^ prefix, ~ contains, $ suffix
    std::string text;
};
struct SymbolRule {
    std::vector<Condition> all;
    std::string language, toolchain;
    std::uint32_t formats = kAll;
};

}  // namespace

// ---- the table -------------------------------------------------------------------------------------------------------------------------------

struct Table::Impl {
    enum class Kind : std::uint8_t { String, Import, Section, Format, Rich };
    struct Rule {
        Kind kind = Kind::String;
        std::uint32_t formats = kAll;
        std::string language, toolchain;
        int weight = 0;
        bool specific = false;   // the mark is the language's own, not its family's (a C++ compiler's output is C's family too)
        std::uint32_t min = 1;
        std::string needle, what;
        std::size_t pattern = 0;   // String: the automaton's pattern
    };
    struct Subsume {
        std::string over, under;
        int threshold = 30;
    };
    std::vector<Rule> rules;
    std::vector<SymbolRule> symbols;
    std::vector<Subsume> subsumes;
    std::map<std::string, int, std::less<>> caps;   // language -> most its family marks can add up to
    std::map<std::string, std::string, std::less<>> language_names, toolchain_names;
    std::vector<std::array<std::string, 3>> backends;   // language, toolchain, target

    // The multi-pattern scan (Aho-Corasick over the string rules' needles, as a dense automaton).
    std::vector<std::string> patterns;
    std::vector<std::uint16_t> go;                   // state * 256 + byte -> state
    std::vector<std::uint32_t> out_begin;            // state -> its first output
    std::vector<std::uint32_t> outputs;              // pattern indices
    std::vector<std::uint8_t> has_output;

    void build_automaton();
};

namespace {

std::string unescape(std::string_view s, std::size_t line) {
    std::string out;
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '\\') {
            out.push_back(s[i]);
            continue;
        }
        if (i + 1 >= s.size()) throw FormatError("language signatures", line, "a needle ends with a backslash");
        const char c = s[++i];
        if (c == 'x') {
            const auto v = i + 2 < s.size() + 0 ? text::parse_int<unsigned>(s.substr(i + 1, 2), 16) : std::nullopt;
            if (!v) throw FormatError("language signatures", line, "\\x needs two hexadecimal digits");
            out.push_back(static_cast<char>(*v));
            i += 2;
        } else {
            out.push_back(c);   // \| \& \\ and any other escaped character: itself
        }
    }
    return out;
}

std::uint32_t formats_of(std::string_view list, std::size_t line) {
    std::uint32_t mask = 0;
    for (const std::string_view part : text::split(list, ',')) {
        const std::string_view name = text::trim(part);
        if (name == "*") mask |= kAll;
        else if (const std::uint32_t bit = container_bit(name); bit != 0) mask |= bit;
        else throw FormatError("language signatures", line, "no container called '" + std::string(name) + "'");
    }
    return mask;
}

std::vector<Condition> conditions_of(std::string_view needle, std::size_t line) {
    std::vector<Condition> out;
    for (const std::string_view part : text::split(needle, '&')) {
        if (part.size() < 2 || (part[0] != '^' && part[0] != '~' && part[0] != '$'))
            throw FormatError("language signatures", line, "a symbol test starts with ^ ~ or $ and names something");
        out.push_back({part[0], std::string(part.substr(1))});
    }
    return out;
}

bool matches(const std::vector<Condition>& all, std::string_view name) {
    for (const Condition& c : all) {
        switch (c.kind) {
            case '^': if (!name.starts_with(c.text)) return false; break;
            case '$': if (!name.ends_with(c.text)) return false; break;
            default: if (name.find(c.text) == std::string_view::npos) return false; break;
        }
    }
    return true;
}

}  // namespace

Table::Table() : impl_(std::make_unique<Impl>()) {}
Table::~Table() = default;
Table::Table(Table&&) noexcept = default;
Table& Table::operator=(Table&&) noexcept = default;

void Table::Impl::build_automaton() {
    // a trie of the needles, then the failure links folded into a dense transition table
    std::map<std::string, std::size_t> index;
    for (Rule& r : rules) {
        if (r.kind != Kind::String) continue;
        const auto [it, fresh] = index.emplace(r.needle, patterns.size());
        if (fresh) patterns.push_back(r.needle);
        r.pattern = it->second;
    }
    std::vector<std::array<std::int32_t, 256>> trie(1);
    trie[0].fill(-1);
    std::vector<std::vector<std::uint32_t>> own(1);
    for (std::size_t p = 0; p < patterns.size(); ++p) {
        std::size_t s = 0;
        for (const char ch : patterns[p]) {
            const auto b = static_cast<std::uint8_t>(ch);
            if (trie[s][b] < 0) {
                trie[s][b] = static_cast<std::int32_t>(trie.size());
                trie.emplace_back();
                trie.back().fill(-1);
                own.emplace_back();
            }
            s = static_cast<std::size_t>(trie[s][b]);
        }
        own[s].push_back(static_cast<std::uint32_t>(p));
    }
    if (trie.size() >= 65535) throw FormatError("language signatures", 0, "too many needles for the scan");
    const std::size_t n = trie.size();
    std::vector<std::uint32_t> fail(n, 0);
    go.assign(n * 256, 0);
    std::vector<std::uint32_t> queue;
    for (int b = 0; b < 256; ++b) {
        if (trie[0][b] >= 0) {
            go[static_cast<std::size_t>(b)] = static_cast<std::uint16_t>(trie[0][b]);
            queue.push_back(static_cast<std::uint32_t>(trie[0][b]));
        }
    }
    for (std::size_t head = 0; head < queue.size(); ++head) {
        const std::uint32_t s = queue[head];
        for (const std::uint32_t o : own[fail[s]]) own[s].push_back(o);   // (the failure state is earlier in the queue: its outputs are complete)
        for (int b = 0; b < 256; ++b) {
            const std::int32_t t = trie[s][b];
            if (t >= 0) {
                fail[static_cast<std::size_t>(t)] = go[static_cast<std::size_t>(fail[s]) * 256 + static_cast<std::size_t>(b)];
                go[static_cast<std::size_t>(s) * 256 + static_cast<std::size_t>(b)] = static_cast<std::uint16_t>(t);
                queue.push_back(static_cast<std::uint32_t>(t));
            } else {
                go[static_cast<std::size_t>(s) * 256 + static_cast<std::size_t>(b)] = go[static_cast<std::size_t>(fail[s]) * 256 + static_cast<std::size_t>(b)];
            }
        }
    }
    out_begin.assign(n + 1, 0);
    has_output.assign(n, 0);
    for (std::size_t s = 0; s < n; ++s) {
        out_begin[s] = static_cast<std::uint32_t>(outputs.size());
        outputs.insert(outputs.end(), own[s].begin(), own[s].end());
        has_output[s] = own[s].empty() ? 0 : 1;
    }
    out_begin[n] = static_cast<std::uint32_t>(outputs.size());
}

Table Table::parse(std::string_view text_in) {
    Table t;
    Impl& im = *t.impl_;
    std::size_t line_no = 0;
    for (const std::string_view raw : text::split(text_in, '\n')) {
        ++line_no;
        std::string_view line = raw;
        if (const std::size_t hash = line.find('#'); hash != std::string_view::npos && text::trim(line.substr(0, hash)).empty()) line = {};
        line = text::trim(line);
        if (line.empty()) continue;
        // the fields: split at `|` that is not escaped
        std::vector<std::string> f;
        std::string cur;
        for (std::size_t i = 0; i < line.size(); ++i) {
            if (line[i] == '\\' && i + 1 < line.size() && (line[i + 1] == '|' || line[i + 1] == '\\')) {
                cur.push_back('\\');
                cur.push_back(line[++i]);
            } else if (line[i] == '|') {
                f.emplace_back(text::trim(cur));
                cur.clear();
            } else {
                cur.push_back(line[i]);
            }
        }
        f.emplace_back(text::trim(cur));
        const std::string& kind = f[0];
        const auto bad = [&](const std::string& why) -> void { throw FormatError("language signatures", line_no, why); };
        if (kind == "name") {
            if (f.size() != 4) bad("name | language-or-toolchain | id | text");
            (f[1] == "language" ? im.language_names : im.toolchain_names)[f[2]] = f[3];
        } else if (kind == "subsumes") {
            if (f.size() != 4) bad("subsumes | over | under | threshold");
            const auto v = text::parse_int<int>(f[3], 10);
            if (!v) bad("the threshold is a number");
            im.subsumes.push_back({f[1], f[2], *v});
        } else if (kind == "cap") {
            if (f.size() != 3) bad("cap | language | most");
            const auto v = text::parse_int<int>(f[2], 10);
            if (!v) bad("the cap is a number");
            im.caps[f[1]] = *v;
        } else if (kind == "backend") {
            if (f.size() != 4) bad("backend | language | toolchain | target");
            im.backends.push_back({f[1], f[2], f[3]});
        } else if (kind == "symbol") {
            if (f.size() < 8) bad("symbol | formats | language | toolchain | 0 | 1 | tests | what");
            im.symbols.push_back({conditions_of(f[6], line_no), f[2], f[3], formats_of(f[1], line_no)});
        } else if (kind == "string" || kind == "import" || kind == "section" || kind == "format" || kind == "rich") {
            if (f.size() < 8) bad("kind | formats | language | toolchain | weight | min | needle | what");
            Impl::Rule r;
            r.kind = kind == "string" ? Impl::Kind::String : kind == "import" ? Impl::Kind::Import : kind == "section" ? Impl::Kind::Section : kind == "rich" ? Impl::Kind::Rich : Impl::Kind::Format;
            r.formats = formats_of(f[1], line_no);
            r.language = f[2];
            r.toolchain = f[3];
            r.specific = !f[4].empty() && f[4].back() == '!';
            if (r.specific) f[4].pop_back();
            const auto w = text::parse_int<int>(f[4], 10);
            const auto m = text::parse_int<std::uint32_t>(f[5], 10);
            if (!w || *w < 1 || *w > 100) bad("the weight is 1..100");
            if (!m || *m < 1) bad("min is 1 or more");
            r.weight = *w;
            r.min = *m;
            r.needle = r.kind == Impl::Kind::String ? unescape(f[6], line_no) : f[6];
            if (r.needle.empty()) bad("an empty needle");
            if (r.kind == Impl::Kind::String && r.needle.size() < 3) bad("a needle of fewer than three bytes matches everywhere");
            if (r.kind == Impl::Kind::Import || r.kind == Impl::Kind::Format) r.needle = text::lower(r.needle);
            r.what = f[7];
            im.rules.push_back(std::move(r));
        } else {
            bad("unknown kind '" + kind + "'");
        }
    }
    im.build_automaton();
    return t;
}

const Table& Table::standard() {
    static const Table table = parse(kEmbeddedSignatures);
    return table;
}

std::size_t Table::rules() const { return impl_->rules.size() + impl_->symbols.size(); }

std::string Table::display(std::string_view language) const {
    const auto it = impl_->language_names.find(language);
    return it == impl_->language_names.end() ? std::string(language) : it->second;
}

std::string Table::toolchain_name(std::string_view id) const {
    const auto it = impl_->toolchain_names.find(id);
    return it == impl_->toolchain_names.end() ? std::string(id) : it->second;
}

std::string Table::back_end(std::string_view language, std::string_view toolchain) const {
    std::string any;
    for (const auto& b : impl_->backends) {
        if (b[0] != language) continue;
        if (b[1] == toolchain) return b[2];
        if (b[1] == "*") any = b[2];
    }
    return any;
}

// ---- detecting ---------------------------------------------------------------------------------------------------------------------------------

Named of_symbol(std::string_view name, const Table& table) {
    for (const SymbolRule& r : table.impl().symbols)
        if (matches(r.all, name)) return {r.language, r.toolchain};
    return {};
}
Named of_symbol(std::string_view name) { return of_symbol(name, Table::standard()); }

const Candidate* Verdict::find(std::string_view language) const {
    for (const Candidate& c : candidates)
        if (c.language == language) return &c;
    return nullptr;
}

namespace {

constexpr std::size_t kScanLimit = std::size_t{48} << 20;

// Counts of each pattern in the file (the head and the tail of one beyond the limit).
void scan(const Table::Impl& im, ByteView file, std::vector<std::uint32_t>& counts) {
    counts.assign(im.patterns.size(), 0);
    if (im.patterns.empty()) return;
    const auto run = [&](ByteView part) {
        const std::uint16_t* go = im.go.data();
        const std::uint8_t* has = im.has_output.data();
        std::uint32_t s = 0;
        for (const std::uint8_t b : part) {
            s = go[(static_cast<std::size_t>(s) << 8) | b];
            if (has[s] != 0) {
                for (std::uint32_t o = im.out_begin[s]; o < im.out_begin[s + 1]; ++o) {
                    std::uint32_t& c = counts[im.outputs[o]];
                    if (c < 1000000) ++c;
                }
            }
        }
    };
    if (file.size() <= kScanLimit) {
        run(file);
    } else {
        run(file.first(kScanLimit / 2));
        run(file.last(kScanLimit / 2));
    }
}

bool name_matches(const std::string& have, const std::string& want) {
    if (!want.empty() && want.back() == '*') return have.starts_with(std::string_view(want).substr(0, want.size() - 1));
    return have == want;
}

std::string shown(const std::string& needle) {
    std::string s;
    for (const char ch : needle) {
        const auto b = static_cast<std::uint8_t>(ch);
        if (b < 0x20 || b > 0x7E) return {};   // a binary needle: the text of the rule says it
        s.push_back(ch);
    }
    return s;
}

struct Bucket {
    int weight = 0;
    int specific = 0;   // the part of `weight` that is the language's own marks
    std::map<std::string, int> toolchains;   // weight by toolchain ("-" not counted)
    std::vector<std::pair<int, std::string>> marks;   // weight, evidence
};

}  // namespace

Verdict detect(ByteView file, const Table& table) {
    const Table::Impl& im = table.impl();
    Verdict v;
    const Facts facts = read_container(file);
    v.container = facts.container_name;
    if (facts.container == kOther) {   // not a program any reader here knows: nothing to scan for
        v.note = "not an executable, object or class file";
        return v;
    }
    const std::uint32_t mask = facts.container == kAr ? (kAr | kPe | kElf | kMacho) : facts.container == kDotnet ? (kDotnet | kPe) : facts.container;

    std::vector<std::uint32_t> counts;
    scan(im, file, counts);

    std::map<std::string, Bucket> by_language;
    const auto add = [&](const std::string& language, const std::string& toolchain, int weight, std::string evidence, bool specific = false) {
        Bucket& b = by_language[language];
        b.weight += weight;
        if (specific) b.specific += weight;
        if (toolchain != "-") b.toolchains[toolchain] += weight;
        b.marks.emplace_back(weight, std::move(evidence));
    };

    for (const Table::Impl::Rule& r : im.rules) {
        // a managed assembly takes only the rules that name it (its native runtime marks are the CLR's, not a language's)
        if ((r.formats & mask) == 0) continue;
        if (facts.container == kDotnet && (r.formats & kDotnet) == 0) continue;
        switch (r.kind) {
            case Table::Impl::Kind::String: {
                const std::uint32_t n = counts[r.pattern];
                if (n < r.min) break;
                const std::string show = shown(r.needle);
                add(r.language, r.toolchain, r.weight, r.what + (show.empty() ? "" : " (" + show + (n > 1 ? std::format(" x{}", n) : "") + ")"), r.specific);
                break;
            }
            case Table::Impl::Kind::Import:
                for (const std::string& have : facts.imports)
                    if (name_matches(have, r.needle)) {
                        add(r.language, r.toolchain, r.weight, r.what + " (imports " + have + ")", r.specific);
                        break;
                    }
                break;
            case Table::Impl::Kind::Section:
                for (const std::string& have : facts.sections)
                    if (name_matches(have, r.needle)) {
                        add(r.language, r.toolchain, r.weight, r.what + " (section " + have + ")", r.specific);
                        break;
                    }
                break;
            case Table::Impl::Kind::Rich: {
                const auto id = text::parse_int<std::uint32_t>(r.needle.starts_with("0x") ? r.needle.substr(2) : r.needle, 16);
                std::uint32_t n = 0;
                for (const Facts::RichRecord& rec : facts.rich)
                    if (id && rec.product == *id && rec.build == facts.rich_build) n += rec.count;
                if (n >= r.min && facts.rich_build != 0) add(r.language, r.toolchain, r.weight, std::format("{} (Rich header: {} object{}, build {})", r.what, n, n == 1 ? "" : "s", facts.rich_build), r.specific);
                break;
            }
            case Table::Impl::Kind::Format:
                if (r.needle == facts.container_name) add(r.language, r.toolchain, r.weight, r.what, r.specific);
                break;
        }
    }
    for (const auto& [language, evidence] : facts.notes) add(language, "-", 1, evidence);

    // the function names: what each says, and the languages whose names there are
    std::map<std::pair<std::string, std::string>, Part> parts;
    std::size_t plain = 0;
    std::string plain_example;
    for (const std::string& name : facts.symbols) {
        if (name.empty()) continue;
        std::string_view n = name;
        const Named named = of_symbol(n, table);
        if (!named.language.empty()) {
            Part& p = parts[{named.language, named.toolchain}];
            if (p.functions++ == 0) {
                p.language = named.language;
                p.toolchain = named.toolchain;
                p.example = name.substr(0, 96);
            }
        } else if (std::all_of(n.begin(), n.end(), [](char ch) { return std::isalnum(static_cast<unsigned char>(ch)) || ch == '_'; })) {
            if (plain++ == 0) plain_example = name.substr(0, 96);
        }
    }
    for (auto& kv : parts) {
        const Part& p = kv.second;
        v.parts.push_back(p);
        if (p.functions >= 3) add(p.language, p.toolchain, std::min<int>(30, 15 + static_cast<int>(p.functions) / 4), std::format("{} function names are {}'s ({})", p.functions, table.display(p.language), p.example));
    }
    if (plain != 0) v.parts.push_back({"c", "-", plain, plain_example});
    std::stable_sort(v.parts.begin(), v.parts.end(), [](const Part& a, const Part& b) { return a.functions > b.functions; });
    if (facts.symbols.empty() && (facts.container == kElf || facts.container == kMacho || facts.container == kPe))
        v.note = "no function names in the file (stripped, or names only by ordinal): the verdict rests on the file's other marks";

    // each language's confidence, and the toolchain its marks name most
    struct Scored {
        std::string language, toolchain;
        int confidence = 0;
        bool specific = false;
        std::vector<std::pair<int, std::string>> marks;
    };
    std::map<std::string, Scored> scored;
    for (auto& [language, b] : by_language) {
        Scored s;
        s.language = language;
        int family = b.weight - b.specific;
        if (const auto cap = im.caps.find(language); cap != im.caps.end()) family = std::min(family, cap->second);
        s.confidence = std::min(99, b.specific + family);
        s.specific = b.specific > 0;
        int best = 0;
        s.toolchain = "-";
        for (const auto& [tc, w] : b.toolchains)
            if (w > best) best = w, s.toolchain = tc;
        s.marks = std::move(b.marks);
        scored.emplace(language, std::move(s));
    }
    for (const Table::Impl::Subsume& sub : im.subsumes) {
        const auto over = scored.find(sub.over), under = scored.find(sub.under);
        if (over == scored.end() || under == scored.end()) continue;
        if (over->second.confidence < sub.threshold || under->second.specific) continue;   // (a language with a mark of its own stays beside the other)
        if (over->second.toolchain == "-") over->second.toolchain = under->second.toolchain;
        scored.erase(under);
    }
    for (auto& [language, s] : scored) {
        if (s.confidence < 20) continue;
        std::stable_sort(s.marks.begin(), s.marks.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        Candidate c;
        c.language = s.language;
        c.toolchain = s.toolchain;
        c.confidence = s.confidence;
        for (auto& m : s.marks) c.evidence.push_back(std::move(m.second));
        v.candidates.push_back(std::move(c));
    }
    std::stable_sort(v.candidates.begin(), v.candidates.end(), [](const Candidate& a, const Candidate& b) { return a.confidence > b.confidence; });
    return v;
}

Verdict detect(ByteView file) { return detect(file, Table::standard()); }

Verdict detect(const std::filesystem::path& file) {
    try {
        const fs::MappedFile mapped(file);
        return detect(mapped.view(), Table::standard());
    } catch (const Error& e) {
        Verdict v;
        v.note = e.what();
        return v;
    }
}

std::string Verdict::summary() const {
    const Candidate* c = primary();
    if (c == nullptr) return "language not established";
    const Table& table = Table::standard();
    std::string s = table.display(c->language);
    if (c->toolchain != "-") s += " (" + table.toolchain_name(c->toolchain) + ")";
    s += std::format(", {}%", c->confidence);
    std::string why;
    for (std::size_t i = 0; i < c->evidence.size() && i < 2; ++i) why += (i == 0 ? ": " : "; ") + c->evidence[i];
    s += why;
    for (std::size_t i = 1; i < candidates.size() && i < 3; ++i) {
        const Candidate& o = candidates[i];
        s += std::format("; also {} {}%", table.display(o.language), o.confidence);
    }
    return s;
}

std::string Verdict::report() const {
    const Table& table = Table::standard();
    std::string s = std::format("container: {}\n", container.empty() ? "unreadable" : container);
    if (candidates.empty()) s += "language: not established\n";
    for (const Candidate& c : candidates) {
        s += std::format("language: {}{} {}%\n", table.display(c.language), c.toolchain == "-" ? "" : " (" + table.toolchain_name(c.toolchain) + ")", c.confidence);
        for (const std::string& e : c.evidence) s += "    " + e + "\n";
    }
    if (!parts.empty()) {
        s += "functions by language:\n";
        for (const Part& p : parts) s += std::format("    {:<10} {:>6}  e.g. {}\n", table.display(p.language), p.functions, p.example);
    }
    if (!note.empty()) s += "note: " + note + "\n";
    return s;
}

}  // namespace cb::formats::language
