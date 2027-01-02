// The variables and tables of a program: found, named, and defined with what they hold (source/plain_names.hpp).
//
// An object starts where the symbol file says one does; in a program with none, where the code or a relocation refers to, and it runs to the next. So
// without symbols a table the code also reaches into the middle of is cut there: its parts follow each other in the data file as in the program.
//
// Microsoft's linker puts constants among the code too (help ids, interface ids, tables of numbers): what the code refers to there and nothing runs
// is an object as well.
//
// A number need not be the address of what it is about: a loop that counts a pointer up ends at the address after its table, which is the next
// object's (so does the runtime library's list of start-up functions), and a table whose index starts at 0x400 is written as the place 0x400 elements before it. Both are written from their own table, since
// the next object need not lie behind it in a program that is built again.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <format>

#include "core/regex.hpp"
#include "core/text.hpp"
#include "plain_names_internal.hpp"
#include "symbols/demangle.hpp"

namespace cb::source::plain_names::internal {

namespace {

// A section of the program that holds data, and what the file has of it.
struct Block {
    std::uint32_t start = 0, end = 0;
    ByteView bytes;            // from `start`; what is past it is zero
    bool among_code = false;   // constants between two functions
};

struct Object {
    std::uint32_t start = 0, end = 0;
    std::string name;
    std::string type;       // of one element
    std::uint32_t width = 4;
    bool array = false;
    bool wanted = false;    // something refers to it, or the symbol file names it
    std::uint32_t size() const { return end - start; }
};

// How the texts call a place now: `#define iRam0040c3d0 (*(int4 *)0x0040c3d0)`.
struct Use {
    std::string macro, type;
    std::uint32_t address = 0;
    std::size_t times = 0;
};

std::uint32_t width_of(std::string_view type) {
    if (type.ends_with('*')) return 4;
    static const std::map<std::string, std::uint32_t, std::less<>> widths = {
        {"int1", 1}, {"uint1", 1}, {"xunknown1", 1}, {"char", 1}, {"bool", 1}, {"undefined", 1}, {"undefined1", 1}, {"int2", 2}, {"uint2", 2}, {"xunknown2", 2}, {"undefined2", 2},
        {"int4", 4}, {"uint4", 4}, {"xunknown4", 4}, {"undefined4", 4}, {"float4", 4}, {"int8", 8}, {"uint8", 8}, {"xunknown8", 8}, {"undefined8", 8}, {"float8", 8}};
    const auto found = widths.find(type);
    return found == widths.end() ? 0 : found->second;
}

std::string label_of(std::string_view type) {
    std::string out;
    for (const char c : type) {
        if (c == '*') out += "ptr";
        else if (std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_') out += c;
    }
    return out;
}

// A text as C writes it; long ones over several lines.
std::string quoted(std::string_view text, bool wide) {
    const std::string open = wide ? "L\"" : "\"";
    std::string out = open;
    std::size_t line = 0;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const auto c = static_cast<unsigned char>(text[i]);
        std::string piece;
        switch (c) {
            case '\n': piece = "\\n"; break;
            case '\r': piece = "\\r"; break;
            case '\t': piece = "\\t"; break;
            case '"': piece = "\\\""; break;
            case '\\': piece = "\\\\"; break;
            case '?': piece = i > 0 && text[i - 1] == '?' ? "\\?" : "?"; break;   // (no trigraph)
            default: piece = text::is_printable(c) ? std::string(1, static_cast<char>(c)) : std::format("\\{:03o}", c);
        }
        out += piece;
        line += piece.size();
        if (line >= 100 && i + 1 < text.size()) {
            out += "\"\n    " + open;
            line = 0;
        }
    }
    return out + "\"";
}

class DataNamer {
public:
    DataNamer(Program& program, const Evidence& evidence, Names& names, Made& made)
        : program_(program), evidence_(evidence), image_(*evidence.image), names_(names), made_(made), base_(static_cast<std::uint32_t>(image_.header().image_base)) {}

    void run() {
        find_blocks();
        find_functions();
        read_uses();
        note_steps();
        find_objects();
        if (objects_.empty()) return;
        name_objects();
        shape_objects();
        rewrite();
        define();
    }

private:
    // ---- the program's data -------------------------------------------------------------------------------------------------------------------

    void find_blocks() {
        for (const formats::pe::Section& s : image_.sections()) {
            // (a keyboard layout has its one function in .data, which may be run but does not say it holds code)
            const bool code = s.is_code() && (s.characteristics & formats::pe::kScnCntCode) != 0;
            if (code || s.name == ".rsrc" || s.name == ".reloc" || s.name == ".edata" || s.name == ".idata" || s.name.starts_with(".debug")) continue;
            const std::uint32_t size = s.virtual_size != 0 ? s.virtual_size : s.raw_size;
            const ByteView held = image_.section_data(s);
            blocks_.push_back({base_ + s.virtual_address, base_ + s.virtual_address + size, held.first(std::min<std::size_t>(held.size(), size))});
        }
        for (const std::uint64_t rva : image_.base_relocs()) {
            const auto at = static_cast<std::uint32_t>(rva) + base_;
            if (const auto held = image_.read_rva(rva, 4)) pointers_.emplace(at, le32(*held));
        }
        for (const auto& [at, to] : pointers_) targets_.insert(to);
        find_blocks_among_code();
        // (the loader's own tables among the data: imports, exports, the load configuration)
        for (const std::size_t index : {std::size_t{0}, std::size_t{1}, std::size_t{12}, std::size_t{6}}) {
            const formats::pe::DataDirectory d = image_.directory(index);
            if (d.size != 0) loaders_.emplace_back(base_ + d.rva, base_ + d.rva + d.size);
        }
    }
    // What the program refers to in a section of code and never runs, as far as the next byte it runs.
    void find_blocks_among_code() {
        if (!evidence_.is_code) return;
        std::set<std::uint32_t> places = targets_;
        if (places.empty())   // (a program that cannot be moved lists no address: the numbers of its C)
            for (const auto& [name, text] : program_.texts)
                for (const Token& t : tokens(text))
                    if (const auto n = t.number ? number_at(text, t) : std::nullopt) places.insert(n->value);
        for (const formats::pe::Section& s : image_.sections()) {
            if (!s.is_code() || (s.characteristics & formats::pe::kScnCntCode) == 0) continue;
            const ByteView held = image_.section_data(s);
            const std::uint32_t start = base_ + s.virtual_address;
            const auto size = static_cast<std::uint32_t>(std::min<std::size_t>(held.size(), s.virtual_size != 0 ? s.virtual_size : s.raw_size));
            std::uint32_t done = start;
            for (auto at = places.lower_bound(start); at != places.end() && *at < start + size; ++at) {
                if (*at < done || evidence_.is_code(*at)) continue;
                std::uint32_t end = *at;
                while (end < start + size && !evidence_.is_code(end)) ++end;
                // Breakpoints pad what is there to sixteen bytes: each piece between them is a table, or code nothing is seen to call (Windows 95's LZ32
                // finds its way to 16 bits by a pointer to such). Windows NT 4's OLEAUT32 has its virtual tables there, SHELL32 its special folders.
                static constexpr std::uint8_t kPadding[] = {0xCC, 0xCC, 0xCC, 0xCC};
                if (const auto pad = std::ranges::search(held.subspan(*at - start, end - *at), kPadding); !pad.empty()) {
                    const auto length = static_cast<std::uint32_t>(pad.begin() - held.subspan(*at - start, end - *at).begin());
                    end = *at + length;
                    if (length == 0 || !reads_as_data(*at, held.subspan(*at - start, length))) {
                        done = std::max(end, *at + 1);
                        continue;
                    }
                }
                done = end;
                blocks_.push_back({*at, end, held.subspan(*at - start, end - *at), true});
            }
        }
    }
    // Whether what is among the code is no function: its first word is an address the loader corrects, it begins as none does, or nothing in it goes back or away.
    bool reads_as_data(std::uint32_t at, ByteView held) const {
        if (pointers_.contains(at) || held[0] == 0x00 || (held.size() > 1 && held[0] == 0xFF && held[1] == 0xFF)) return true;
        return std::ranges::none_of(held, [](std::uint8_t b) { return b == 0xC3 || b == 0xC2 || b == 0xCB || b == 0xCA || b == 0xE9 || b == 0xEB || b == 0xFF; });
    }
    static std::uint32_t le32(ByteView b) { return std::uint32_t{b[0]} | std::uint32_t{b[1]} << 8 | std::uint32_t{b[2]} << 16 | std::uint32_t{b[3]} << 24; }

    const Block* block_of(std::uint32_t at) const {
        for (const Block& b : blocks_)
            if (at >= b.start && at < b.end) return &b;
        return nullptr;
    }
    bool is_loaders(std::uint32_t at) const {
        return std::ranges::any_of(loaders_, [&](const auto& r) { return at >= r.first && at < r.second; });
    }
    // Is a number in the code an address? A program that can be moved says which numbers are; of one that cannot, any that is where its data or a
    // function is.
    bool is_address(std::uint32_t value) const {
        if (!pointers_.empty()) return targets_.contains(value);
        return value >= 0x10000 && (functions_.contains(value) || block_of(value) != nullptr);
    }

    void find_functions() {
        for (const auto& [address, name] : program_.places)
            if (program_.texts.find(name) != nullptr) functions_.emplace(static_cast<std::uint32_t>(address), name);
        for (const auto& [address, name] : functions_) function_at_.emplace(name, address);
    }

    // ---- how the texts call it ------------------------------------------------------------------------------------------------------------------

    void read_uses() {
        static const Regex define(R"(^#define (\w+) \(\*\((.+) \*\)0x([0-9a-f]{8})\)\n)", RegexFlags::Multiline);
        std::map<std::uint32_t, std::string> imported;
        for (const formats::pe::Import& i : image_.imports()) imported.emplace(static_cast<std::uint32_t>(i.slot_va), i.name);
        program_.header = define.replace_all(program_.header, [&](const RegexMatch& m) -> std::string {
            Use use{std::string(m.group(1)), std::string(m.group(2)), *text::parse_int<std::uint32_t>(m.group(3), 16), 0};
            if (const auto import = imported.find(use.address); import != imported.end() && use.type == "int4")
                if (const symbols::prototypes::Prototype* p = evidence_.sdk->prototype(import->second)) return handed_on(use.macro, import->second, *p);
            if (block_of(use.address) == nullptr || is_loaders(use.address)) return std::string(m.whole());
            use_of_.emplace(use.macro, uses_.size());
            uses_.push_back(std::move(use));
            return {};
        });
        for (const auto& [name, text] : program_.texts) {
            for (const Token& t : tokens(text)) {
                if (!t.number) {
                    const auto at = use_of_.find(t.text);
                    if (at == use_of_.end()) continue;
                    ++uses_[at->second].times;
                    note_user(uses_[at->second].address, name);
                } else if (const auto n = number_at(text, t); n && block_of(n->value) != nullptr && !is_loaders(n->value) && (is_address(n->value) || far_up(n->value))) {
                    referred_.insert(n->value);
                    note_user(n->value, name);
                } else if (const auto less = taken_away(text, t)) {
                    referred_.insert(less->value);
                    note_user(less->value, name);
                }
            }
            for (const auto& [variable, as] : passed_as(*evidence_.sdk, text)) {
                const auto at = use_of_.find(variable);
                if (at != use_of_.end() && as.names.size() == 1) passed_[uses_[at->second].address].insert(*as.names.begin());
            }
            for (const readable::Call& call : readable::calls(text)) {   // (an address passed as it is)
                const symbols::prototypes::Prototype* p = evidence_.sdk->prototype(call.function);
                if (p == nullptr) continue;
                for (std::size_t k = 0; k < call.args.size() && k < p->parameters.size(); ++k) {
                    std::string_view arg = text::trim(std::string_view(call.args[k]).substr(0, call.args[k].find("/*")));
                    const bool negative = arg.starts_with('-');
                    if (negative) arg.remove_prefix(1);
                    const auto value = literal(arg);
                    const std::uint32_t at = value ? (negative ? 0u - *value : *value) : 0;
                    if (at != 0 && block_of(at) != nullptr) passed_[at].insert(p->parameters[k].name);
                }
            }
        }
    }
    // What the loader put in an import's place, handed on as a number: the function's address. (`SetupCommitFileQueueW(a1,a2,iRam74309158,a4)` is INTL.CPL's, with
    // Windows' own SetupDefaultQueueCallbackW.) It is declared with its arguments, for its name to the linker counts them.
    static std::string handed_on(const std::string& macro, const std::string& name, const symbols::prototypes::Prototype& p) {
        std::string args;
        for (std::size_t i = 0; i < p.parameters.size(); ++i) args += i == 0 ? "int4" : ",int4";
        return std::format("int __{} {}({});\n#define {} ((int4){})\n", p.convention, name, args.empty() ? "void" : args, macro, name);
    }
    static std::optional<std::uint32_t> literal(std::string_view word) {
        if (word.size() < 6 || !word.starts_with("0x")) return std::nullopt;
        return text::parse_int<std::uint32_t>(word.substr(2), 16);
    }
    void note_user(std::uint32_t address, const std::string& function) {
        std::vector<std::string>& users = users_[address];
        if (std::ranges::find(users, function) == users.end()) users.push_back(function);
    }

    // The text at an address nothing uses as anything else.
    std::optional<Text> text_at(std::uint32_t at) const {
        if (used_as_data_.contains(at) || is_loaders(at)) return std::nullopt;
        if (const auto name = symbols_.find(at); name != symbols_.end()) return std::nullopt;
        const auto found = string_at(at);
        // (two characters that no compiler put there: they stand where no text begins. EVENTLOG's descriptions of its calls, `30 40 00`, were cut in the middle.)
        if (found && at % 4 != 0 && found->text.size() < 3) return std::nullopt;
        if (const auto step = steps_.find(at); found && step != steps_.end() && step->second > (found->wide ? 2u : 1u)) return std::nullopt;
        return found;
    }
    // (an address the loader corrects is none, whatever its four bytes spell: `X3Cu` for 75433358, the first word of a table of PJLMON's)
    std::optional<Text> string_at(std::uint32_t at) const { return pointers_.contains(at) ? std::nullopt : evidence_.string_at(at); }

    // ---- the objects ----------------------------------------------------------------------------------------------------------------------------

    // An address an index is added to in steps longer than a letter is a table's, whatever text stands at its start: `i * 0x2c + 0x7476e018` is the name in a table of
    // a number and a name each. VSWORD of Windows NT 4 took every name but the first from behind `"Mac Word 4.0"`, and copied over its own stack what it found there.
    void note_steps() {
        for (const auto& [name, text] : program_.texts)
            for (const Token& t : tokens(text))
                if (const auto n = t.number ? number_at(text, t) : std::nullopt; n && is_address(n->value))
                    if (const std::uint32_t step = stride_beside(text, *n); step > 1) steps_[n->value] = std::max(steps_[n->value], step);
    }

    void find_objects() {
        for (const auto& [at, linker] : evidence_.symbols) {
            if (block_of(at) == nullptr || is_loaders(at) || functions_.contains(at)) continue;
            if (linker.starts_with("__imp_") || linker.starts_with("??_C@") || linker.find('$') != std::string::npos) continue;
            std::string name = linker;
            if (const auto qualified = name.starts_with('?') ? symbols::demangle::short_name(name) : std::nullopt) name = *qualified;
            else name = symbols::demangle::plain(name).name;
            name = text::sanitize_identifier(text::replace_all(name, "::", "_"));
            if (!name.empty() && std::isdigit(static_cast<unsigned char>(name.front())) == 0) symbols_.emplace(at, name);
        }
        const bool named = symbols_.size() >= 2;   // (the edges are the symbol file's)
        for (const Use& use : uses_) used_as_data_.insert(use.address);

        std::set<std::uint32_t> starts;
        for (const auto& [at, name] : symbols_) starts.insert(at);
        if (!named) {
            for (const Use& use : uses_) starts.insert(use.address);
            for (const std::uint32_t at : referred_) starts.insert(at);
            for (const std::uint32_t at : targets_)
                if (block_of(at) != nullptr && !is_loaders(at)) starts.insert(at);
        } else {   // (what the symbol file leaves out: a text of its own, a place before the first name)
            for (const std::uint32_t at : targets_)
                if (block_of(at) != nullptr && !is_loaders(at) && text_at(at) && !inside_named_text(at)) starts.insert(at);
        }
        for (const Block& b : blocks_) starts.insert(b.start);
        for (const auto& [at, name] : functions_)
            if (block_of(at) != nullptr) starts.insert(at);
        for (const auto& [from, to] : loaders_) {
            if (block_of(from) != nullptr) starts.insert(from);
            if (block_of(to) != nullptr) starts.insert(to);
        }
        for (auto at = starts.begin(); at != starts.end(); ++at) {
            const Block* b = block_of(*at);
            if (b == nullptr || is_loaders(*at) || functions_.contains(*at)) continue;
            const auto next = std::next(at);
            Object o;
            o.start = *at;
            o.end = next != starts.end() && *next < b->end ? *next : b->end;
            // (a text with something else after it that nothing marks the start of: two objects)
            for (auto rest = after_text(o); rest; rest = after_text(o)) {
                Object text = o;
                text.end = *rest;
                objects_.emplace(text.start, std::move(text));
                o.start = *rest;
            }
            // (addresses the loader corrects are whole numbers of four bytes: what starts between two of those ends before the first)
            if (const auto first = pointers_.lower_bound(o.start); o.start % 4 != 0 && !b->among_code && first != pointers_.end() && first->first + 4 <= o.end && first->first % 4 == 0) {
                Object front = o;
                front.end = first->first;
                objects_.emplace(front.start, std::move(front));
                o.start = first->first;
            }
            objects_.emplace(o.start, std::move(o));
        }
        join_walked_tables();
        for (const Use& use : uses_)
            if (Object* o = object_at(use.address)) o->wanted = true;
        for (const std::uint32_t at : referred_)
            if (!text_at(at))
                if (Object* o = object_at(at)) o->wanted = true;
        for (const auto& [at, name] : symbols_)
            if (Object* o = object_at(at); o != nullptr && !block_of(at)->among_code) o->wanted = true;
        for (const auto& [name, text] : program_.texts) {
            const std::vector<std::uint32_t> users = objects_in(text);
            for (const Token& t : tokens(text))
                if (const auto n = t.number ? number_at(text, t) : std::nullopt)
                    if (const auto place = meant(text, *n, users)) place->object->wanted = true;
        }
        std::set<std::uint32_t> called;   // (what such a one points at is code, whether or not anything was seen to run it)
        for (const Use& use : uses_)
            if (const Object* o = use.type == "code *" ? object_at(use.address) : nullptr) called.insert(o->start);
        // (what the wanted ones point at is wanted too)
        for (bool any = true; any;) {
            any = false;
            for (const auto& [at, to] : pointers_) {
                const Object* from = object_at(at);
                Object* o = object_at(to);
                if (from == nullptr || o == nullptr || !from->wanted || o->wanted || text_at(to)) continue;
                if (block_of(to)->among_code && called.contains(from->start)) continue;
                o->wanted = any = true;
            }
        }
    }
    // Where what follows an object's text starts, when that is neither zeros nor more text.
    std::optional<std::uint32_t> after_text(const Object& o) const {
        const auto found = string_at(o.start);
        if (!found) return std::nullopt;
        const auto length = static_cast<std::uint32_t>((found->text.size() + 1) * (found->wide ? 2 : 1));
        const std::uint32_t rest = (o.start + length + 3) & ~3u;
        const ByteView held = held_in(o);
        if (rest >= o.end || rest - o.start >= held.size() || is_text(held)) return std::nullopt;
        const ByteView after = held.subspan(rest - o.start);
        return std::ranges::any_of(after, [](std::uint8_t c) { return c != 0; }) ? std::optional<std::uint32_t>(rest) : std::nullopt;
    }
    // A pointer into the middle of a named object is not a text of its own.
    bool inside_named_text(std::uint32_t at) const {
        const auto after = symbols_.upper_bound(at);
        if (after == symbols_.begin()) return false;
        const std::uint32_t start = std::prev(after)->first;
        const auto held = string_at(start);
        return held && at <= start + (held->text.size() + 1) * (held->wide ? 2 : 1) - 1;
    }
    Object* object_at(std::uint32_t at) {
        auto after = objects_.upper_bound(at);
        if (after == objects_.begin()) return nullptr;
        Object& o = std::prev(after)->second;
        return at < o.end ? &o : nullptr;
    }

    void name_objects() {
        std::map<std::string, std::string> called;   // (a global the readable pass named: g_pfnProc)
        for (auto& [at, o] : objects_) {
            if (!o.wanted) continue;
            std::string wanted;
            if (const auto symbol = symbols_.find(at); symbol != symbols_.end()) {
                wanted = names_.has(symbol->second) ? "g_" + symbol->second : symbol->second;
            } else {
                for (const Use& use : uses_)
                    if (use.address == at && use.macro.starts_with("g_")) wanted = use.macro;
                if (!wanted.empty()) {
                    o.name = wanted;   // (it is that place's already)
                    continue;
                }
                const auto passed = passed_.find(at);
                const auto users = users_.find(at);
                if (passed != passed_.end() && passed->second.size() == 1 && !passed->second.begin()->empty()) {
                    static const Regex pointer(R"(^(?:lpsz|lp|psz|p)(?=[A-Z]))");
                    wanted = "g_" + pointer.replace_all(*passed->second.begin(), "");
                } else if (users != users_.end() && users->second.size() == 1) {
                    wanted = users->second.front() + "_data";
                } else {
                    wanted = std::format("{}_{:x}", users == users_.end() ? "table" : "shared", at);
                }
            }
            o.name = names_.unused(wanted);
        }
    }

    ByteView held_in(const Object& o) const {
        const Block* b = block_of(o.start);
        const std::size_t from = o.start - b->start;
        if (from >= b->bytes.size()) return {};
        return b->bytes.subspan(from, std::min<std::size_t>(o.size(), b->bytes.size() - from));
    }
    bool holds_pointers(const Object& o) const {
        const auto first = pointers_.lower_bound(o.start);
        if (first != pointers_.end() && first->first < o.end) return true;
        if (!pointers_.empty() || o.start % 4 != 0) return false;
        const ByteView held = held_in(o);   // (a program that cannot be moved lists none: a table of its functions' addresses)
        for (std::size_t i = 0; i + 4 <= held.size(); i += 4)
            if (functions_.contains(le32(held.subspan(i, 4)))) return true;
        return false;
    }
    bool pointers_fit(const Object& o) const {
        for (auto at = pointers_.lower_bound(o.start); at != pointers_.end() && at->first < o.end; ++at)
            if ((at->first - o.start) % 4 != 0 || at->first + 4 > o.end) return false;
        return true;
    }
    // A table among the code that is followed by code nothing is seen to run, with no padding between: an address the loader corrects that does not lie a whole number
    // of addresses behind the table's start is that code's. (SHELL32's `c_mem`, one address, took 30 KB with it, and was 16-bit numbers then.)
    void end_before_code(Object& o) const {
        if (!pointers_.contains(o.start)) return;
        for (auto at = pointers_.lower_bound(o.start); at != pointers_.end() && at->first < o.end; ++at)
            if ((at->first - o.start) % 4 != 0) {
                o.end = o.start + (at->first - o.start) / 4 * 4;
                return;
            }
        o.end += (4 - o.size() % 4) % 4;
    }
    // Text and the zeros after it, and nothing else.
    static bool is_text(ByteView held) {
        std::size_t printable = 0;
        for (const std::uint8_t c : held) {
            if (c == 0) continue;
            if (!text::is_printable(c) && c != '\n' && c != '\r' && c != '\t') return false;
            ++printable;
        }
        if (held.size() < 3 || held.size() >= 8000 || held[0] == 0 || held[1] == 0 || held.back() != 0) return false;
        const auto first = static_cast<std::size_t>(std::ranges::find(held, std::uint8_t{0}) - held.begin());
        return first == printable || printable * 2 >= held.size();   // (one text and zeros, or texts close together)
    }

    // The 16-bit text an object is, with nothing but zeros after it.
    std::optional<std::string> wide_text(const Object& o) const {
        const auto found = evidence_.string_at(o.start);
        if (!found || !found->wide || o.size() % 2 != 0) return std::nullopt;
        const ByteView held = held_in(o);
        for (std::size_t i = (found->text.size() + 1) * 2; i < held.size(); ++i)
            if (held[i] != 0) return std::nullopt;
        return found->text;
    }

    void shape_objects() {
        std::map<std::uint32_t, std::map<std::string, std::size_t>> types;
        for (const Use& use : uses_) types[use.address][use.type] += use.times + 1;
        for (auto& [at, o] : objects_) {
            if (!o.wanted) continue;
            if (block_of(at)->among_code) end_before_code(o);
            // (a table with addresses whose last number is no whole one takes the next object's first bytes with it: as single bytes its addresses would be the
            // original's. EVENTLOG's interface for remote calls was so, and the first call to the service ended it.)
            else if (holds_pointers(o) && pointers_fit(o)) o.end += (4 - o.size() % 4) % 4;
            const bool pointers = holds_pointers(o) && pointers_fit(o);
            if (const auto of = types.find(at); of != types.end()) {
                o.type = std::ranges::max_element(of->second, {}, [](const auto& t) { return t.second; })->first;
                o.width = width_of(o.type);
            } else if (!pointers && is_text(held_in(o))) {
                o.type = "char";
                o.width = 1;
            } else if (!pointers && wide_text(o)) {
                o.type = "uint2";
                o.width = 2;
            } else {
                o.type = pointers ? "int4" : o.size() % 4 == 0 && at % 4 == 0 ? "uint4" : o.size() % 2 == 0 ? "uint2" : "uint1";
                o.width = width_of(o.type);
            }
            if (o.width == 0 || o.size() % o.width != 0) {
                o.type = "uint1";
                o.width = 1;
            }
            if (pointers && o.width != 4) {
                o.type = "int4";
                o.width = 4;
            }
            if (o.size() % o.width != 0) {
                o.type = "uint1";
                o.width = 1;
            }
            if (o.type.starts_with("float") && !all_finite(o)) o.type = o.width == 4 ? "uint4" : "uint8";
            o.array = o.size() != o.width;
        }
    }

    // ---- the texts rewritten ----------------------------------------------------------------------------------------------------------------------

    // A number of the code, with its sign: an address from 2 GB up is written as a negative number (-0x4015e000 for 0xbfea2000). nullopt for what
    // something is taken away from (x -0x10), and for a small negative number's digits.
    struct Number {
        std::uint32_t value = 0;
        std::size_t at = 0, length = 0;
    };
    static std::optional<Number> number_at(std::string_view text, const Token& t) {
        const auto value = literal(t.text);
        if (!value) return std::nullopt;
        if (t.at == 0 || text[t.at - 1] != '-') return Number{*value, t.at, t.text.size()};
        std::size_t before = t.at - 1;
        while (before > 0 && (text[before - 1] == ' ' || text[before - 1] == '\n')) --before;
        const bool sign = before > 0 && (std::string_view("(,=+?:{&|<>").find(text[before - 1]) != std::string_view::npos || text.substr(0, before).ends_with("return"));
        if (!sign || *value == 0 || *value > 0x80000000u) return std::nullopt;
        return Number{0u - *value, t.at - 1, t.text.size() + 1};
    }

    // An address that is taken away from something: `(a1 + -0x75d65020 >> 5)` is the runtime library's `a1 - _iob`. The edit takes all from the sign on.
    std::optional<Number> taken_away(std::string_view text, const Token& t) const {
        const auto value = literal(t.text);
        if (!value || *value < 0x100000 || t.at < 2) return std::nullopt;
        const auto known = [&](std::uint32_t at) { return !pointers_.empty() && targets_.contains(at) && block_of(at) != nullptr && !is_loaders(at); };
        std::size_t i = t.at;
        const bool minus = text[i - 1] == '-' || (text[i - 1] == ' ' && text[i - 2] == '-');
        if (minus) {
            if (!known(*value)) return std::nullopt;
            i -= text[i - 1] == '-' ? 1 : 2;
            return Number{*value, i, t.at + t.text.size() - i};
        }
        // (from 2 GB up: `a1 + 0x7feab000`)
        if (text[i - 1] != ' ' || text[i - 2] != '+' || !known(0u - *value) || is_address(*value)) return std::nullopt;
        return Number{0u - *value, i - 2, t.at + t.text.size() - (i - 2)};
    }
    // A place the compiler counted from an address of the program's (`lea edi, [table + 8]`, handed on): in its data, and no number a program has by chance.
    bool far_up(std::uint32_t at) const {
        if (at < 0x1000000 || pointers_.empty()) return false;
        const Block* b = block_of(at);
        return b != nullptr && !b->among_code;
    }

    // ---- a number that is about another place than its own ------------------------------------------------------------------------------------------

    struct Place {
        Object* object = nullptr;
        std::int64_t offset = 0;   // from its start
    };
    // What stands on either side of a number: `<` in `(int4 *)0x763e7870 < p`, `+` in `x * 4 + 0x779c3000`.
    struct Beside {
        char before = 0, after = 0;
        bool pointer = false;   // written as one
        bool compared() const { return before == '<' || before == '>' || before == '=' || after == '<' || after == '>' || after == '='; }
        bool ordered() const { return before == '<' || before == '>' || after == '<' || after == '>'; }
        bool added() const { return before == '+' || after == '+'; }
    };
    static Beside beside(std::string_view text, const Number& n) {
        const auto blank = [](char c) { return c == ' ' || c == '\n'; };
        Beside out;
        std::size_t i = n.at;
        while (i > 0 && blank(text[i - 1])) --i;
        while (i > 0 && text[i - 1] == ')') {   // (a cast)
            const std::size_t open = text.rfind('(', i - 1);
            if (open == std::string_view::npos) break;
            const std::string_view type = text.substr(open + 1, i - open - 2);
            if (!std::ranges::all_of(type, [](char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_' || c == ' ' || c == '*'; })) break;
            out.pointer = out.pointer || type.ends_with('*');
            i = open;
            while (i > 0 && blank(text[i - 1])) --i;
        }
        if (i > 0) out.before = text[i - 1];
        if (out.before == '=' && (i < 2 || std::string_view("=!<>").find(text[i - 2]) == std::string_view::npos)) out.before = 0;   // (an assignment)
        std::size_t k = n.at + n.length;
        while (k < text.size() && blank(text[k])) ++k;
        if (k < text.size()) out.after = text[k];
        if (out.after == '!' || (out.after == '=' && text.substr(k, 2) != "==")) out.after = text.substr(k, 2) == "!=" ? '=' : '\0';
        return out;
    }
    // The places a function's C refers to in the objects.
    std::vector<std::uint32_t> objects_in(std::string_view text) {
        std::vector<std::uint32_t> out;
        const auto add = [&](std::uint32_t at) {
            if (object_at(at) != nullptr) out.push_back(at);
        };
        for (const Token& t : tokens(text)) {
            if (!t.number) {
                if (const auto use = use_of_.find(t.text); use != use_of_.end()) add(uses_[use->second].address);
            } else if (const auto n = number_at(text, t); n && is_address(n->value)) {
                add(n->value);
            }
        }
        return out;
    }
    // The object that starts at `at`, where the symbol file or the code says one does.
    Object* starts_at(std::uint32_t at) {
        const auto found = objects_.find(at);
        return found != objects_.end() && (symbols_.size() < 2 || symbols_.contains(at)) ? &found->second : nullptr;
    }
    // A table whose index does not start at 0: a number the function has too is the first index (`0x3ff < a1`, `a1 * 4 + 0x779c3000`).
    Object* behind(std::string_view text, const Number& n) {
        std::uint32_t scale = 1;
        std::string_view before = text.substr(0, n.at);
        static const Regex scaled(R"(\* (0x[0-9a-f]+|[0-9]+)\)? \+\s*$)");
        if (const auto m = scaled.search(before.substr(before.size() - std::min<std::size_t>(before.size(), 24)))) {
            const std::string_view digits = m->group(1);
            scale = (digits.starts_with("0x") ? text::parse_int<std::uint32_t>(digits.substr(2), 16) : text::parse_int<std::uint32_t>(digits, 10)).value_or(1);
        }
        if (block_of(n.value) == nullptr && scale > 1) return behind_far(text, n, scale);
        for (const Token& t : tokens(text)) {
            if (!t.number) continue;
            const auto first = t.text.starts_with("0x") ? text::parse_int<std::uint32_t>(t.text.substr(2), 16) : text::parse_int<std::uint32_t>(t.text, 10);
            if (!first || *first < 2 || *first > 0x1000) continue;
            for (const std::uint32_t index : {*first, *first + 1})
                if (Object* o = starts_at(n.value + index * scale)) return o;
        }
        return nullptr;
    }
    // An address outside the program is a table's whose first index may be a command's or an error's number: the one nearest to it in the text that leads into the
    // program's data says which. (Task Manager's `case 0x9c56: ... wParam * 4 + 0x24f3338` is the table of its update speeds; ODBCJT32's two functions that have
    // `n * 8 + 0x4bd9e98` have `(int2)n == -0x5156` and `n != 0xaea7`: 0xaea7 is the first of its table, and 0xaeaa is in it.)
    Object* behind_far(std::string_view text, const Number& n, std::uint32_t scale) {
        Object* found = nullptr;
        std::size_t nearest = text.size();
        for (const Token& t : tokens(text)) {
            if (!t.number || t.at == n.at) continue;
            auto said = t.text.starts_with("0x") ? text::parse_int<std::uint32_t>(t.text.substr(2), 16) : text::parse_int<std::uint32_t>(t.text, 10);
            if (!said || *said < 2 || *said > 0x1000000) continue;
            const std::string_view before = text.substr(0, t.at);
            if (before.ends_with(" -") && *said <= 0x8000) said = 0x10000 - *said;   // (a number of two bytes)
            const std::size_t away = t.at < n.at ? n.at - t.at : t.at - n.at;
            if (away >= nearest) continue;
            const bool above = text.substr(t.at + t.text.size()).starts_with(" < ");   // (`0x9c55 < a1`: the first is the next)
            const bool below = before.ends_with(" < ");   // (`a1 < 0x9c5a`: the last is the one before)
            const std::uint32_t at = n.value + (*said + (above ? 1u : 0u) - (below ? 1u : 0u)) * scale;
            const Block* b = block_of(at);
            if (b == nullptr || b->among_code || is_loaders(at)) continue;
            if (Object* o = object_at(at); o != nullptr && !text_at(o->start)) {
                found = o;
                nearest = away;
            }
        }
        return found;
    }
    // A table whose first index is a character: `if (c < ' ' || 'x' < c) ... else c[0x763e7850]` is the runtime library's __lookuptable, which begins 20h on.
    // (Microsoft's printf: in POSIX.EXE what lay there was another table's, and a program built again printed no number.)
    Object* behind_a_character(std::string_view text, const Number& n) {
        static constexpr std::size_t kNear = 300;   // (the question stands right before it)
        const std::size_t from = n.at - std::min(n.at, kNear);
        const std::string_view before = text.substr(from, n.at - from);
        const std::size_t less = before.rfind(" < '");
        if (less == std::string_view::npos || less + 5 >= before.size() || before[less + 5] != '\'' || before[less + 4] == '\\') return nullptr;
        Object* o = starts_at(n.value + static_cast<std::uint8_t>(before[less + 4]));
        return o != object_at(n.value) ? o : nullptr;
    }
    // The number that is the first argument of the `_initterm` the one at `at` is the second of. (Two neighbours passed to any other function are two.)
    static std::optional<std::uint32_t> argument_before(std::string_view text, std::size_t at) {
        static const Regex number(R"(\w*initterm\(\s*(?:\([\w *]+\)\s*)?(-?)(0x[0-9a-f]+)\s*,\s*(?:\([\w *]+\)\s*)?$)");
        const std::string_view before = text.substr(0, at);
        const auto m = number.search(before.substr(before.size() - std::min<std::size_t>(before.size(), 60)));
        if (!m) return std::nullopt;
        const auto value = literal(m->group(2));
        return value && !m->group(1).empty() ? std::optional<std::uint32_t>(0u - *value) : value;
    }
    // The place a number is about, where that is not simply what is at it.
    std::optional<Place> meant(std::string_view text, const Number& n, const std::vector<std::uint32_t>& users) {
        const std::uint32_t at = n.value;
        const bool exact = is_address(at);
        const Beside by = beside(text, n);
        const auto place = [&](Object* o) { return o == nullptr ? std::nullopt : std::optional<Place>(Place{o, static_cast<std::int64_t>(at) - static_cast<std::int64_t>(o->start)}); };
        if (by.ordered() && (by.pointer || exact))   // (not `==`: two lists' heads beside each other are two. A walk over an array's second members, from `table + 4`, ends 4 bytes behind the table)
            for (const std::uint32_t from : users)   // (or nearer: a table whose first element is not at its name's place, the runtime library's messages; one padded to 16 bytes, whose
                                                     // end of a walk over third members is in the middle of MSWSOCK's next text)
                if (Object* o = object_at(from); o->end <= at && at <= o->end + (from - o->start)) return place(o);
        if (functions_.contains(at) || (!exact && (pointers_.empty() || block_of(at) == nullptr))) return std::nullopt;
        if (by.compared()) {
            return exact || !by.pointer || !near_target(at) ? std::nullopt : place(object_at(at));
        }
        if (by.before == ',' && exact)   // (the runtime library's ranges, passed as their two ends: `_initterm(&__xc_a, &__xc_z)`)
            if (Object* first = object_at(at - 1); first != nullptr && first->end == at)
                if (const auto from = argument_before(text, n.at); from && object_at(*from) == first) return place(first);
        if (!by.added()) return std::nullopt;
        if (exact && by.before == '+')
            if (Object* o = behind_a_character(text, n)) return place(o);
        if (exact)
            if (Object* o = counted_from_one(at, users)) return place(o);
        // (only where nothing of the program's own is: a place inside a structure may lie a number of the function's away from the next one by chance)
        if (exact && block_of(at) != nullptr && !is_loaders(at)) return std::nullopt;
        if (exact)
            if (Object* o = behind(text, n)) return place(o);
        if (!exact) {
            const auto near = near_target(at);
            return near ? place(object_at(*near)) : std::nullopt;
        }
        const auto next = objects_.upper_bound(at);   // (nothing of the program's own is there: the table after it)
        return next != objects_.end() && next->first - at < 0x1000 ? place(&next->second) : std::nullopt;
    }
    // A table whose first index is 1 is added to from right before its start, which is in the last bytes of the object before it: ADVAPI32's `preS[2fh + j]` with j from
    // 1 is the key schedule behind preS (a password was scrambled another way where the two no longer lay side by side). Not where the function has to do with the
    // one before as well.
    Object* counted_from_one(std::uint32_t at, const std::vector<std::uint32_t>& users) {
        static constexpr std::uint32_t kElement = 4;
        Object* o = object_at(at);
        if (o == nullptr || at == o->start || o->end - at > kElement || o->end - o->start <= kElement || text_at(o->start)) return nullptr;
        if (std::ranges::any_of(users, [&](std::uint32_t from) { return from != at && from >= o->start && from < o->end; })) return nullptr;
        const auto next = objects_.find(o->end);
        return next != objects_.end() ? &next->second : nullptr;
    }
    // The end of a table among the code is the function behind it, and the decompiler wrote that one's name: SHELL32's `while (p < CheckUpdateSFCache)` over
    // c_SpecialDirInfo. Built again, that function is somewhere else. -> the place in the table the function walks
    std::optional<Place> end_named_by_function(std::string_view text, const Token& t, const std::vector<std::uint32_t>& users) {
        static constexpr std::uint32_t kPadding = 16;
        const auto function = function_at_.find(t.text);
        if (function == function_at_.end() || !beside(text, {function->second, t.at, t.text.size()}).ordered()) return std::nullopt;
        const std::uint32_t at = function->second;
        for (const std::uint32_t from : users)
            if (Object* o = object_at(from); o->end <= at && at - o->end < kPadding + (from - o->start)) return Place{o, static_cast<std::int64_t>(at) - static_cast<std::int64_t>(o->start)};
        return std::nullopt;
    }
    // The variable whose address a walk ends before: `p < &DefaultBlockList[0]`. nullopt where the name is not one, or stands for what the variable holds.
    const Use* bound_named_by_variable(std::string_view text, const Token& t) const {
        if (t.number || t.at == 0 || text[t.at - 1] != '&') return nullptr;
        const auto use = use_of_.find(t.text);
        if (use == use_of_.end()) return nullptr;
        const Use& bound = uses_[use->second];
        return beside(text, {bound.address, t.at - 1, t.text.size() + 1}).before == '<' ? &bound : nullptr;
    }
    // The end of a table is the variable behind it, and the decompiler wrote that one's name (PSXSS's ClientIdHashTable, filled up to DefaultBlockList). Built
    // again, that variable is somewhere else. -> the place in the table the function walks
    std::optional<Place> end_named_by_variable(const Use& bound, const std::vector<std::uint32_t>& users) {
        const std::uint32_t at = bound.address;
        for (const std::uint32_t from : users)
            if (Object* o = object_at(from); o->end <= at && at <= o->end + (from - o->start)) return Place{o, static_cast<std::int64_t>(at) - static_cast<std::int64_t>(o->start)};
        return std::nullopt;
    }
    // A table of texts, each in a place of the same size: what follows its first text has no name, and was thought to be something else. Where a function walks
    // from the table's start up to the next name, all of it is the table. (OIPRT400's szSubKeys, `Software`, `Microsoft`, ... each in 32 bytes.)
    void join_walked_tables() {
        if (symbols_.size() < 2) return;   // (the edges are not the symbol file's)
        for (const auto& [at, step] : steps_)   // (the table's start, or a place in its first entry)
            if (const auto after = symbols_.upper_bound(at); after != symbols_.begin() && at - std::prev(after)->first < step) join_entries(std::prev(after)->first, step);
        for (const auto& [name, text] : program_.texts) {
            const std::vector<std::uint32_t> users = objects_in(text);
            for (const Token& t : tokens(text)) {
                std::uint32_t at = 0;
                if (const Use* bound = bound_named_by_variable(text, t)) at = bound->address;
                else if (const auto n = t.number ? number_at(text, t) : std::nullopt; n && is_address(n->value) && beside(text, *n).before == '<') at = n->value;
                if (!symbols_.contains(at)) continue;
                for (const std::uint32_t from : users) {
                    const auto table = objects_.find(from);
                    if (table == objects_.end() || !symbols_.contains(from) || from >= at) continue;
                    std::uint32_t end = table->second.end;
                    while (end < at) {
                        const auto next = objects_.find(end);
                        if (next == objects_.end() || symbols_.contains(end)) break;
                        end = next->second.end;
                    }
                    if (end != at || table->second.end == at) continue;
                    objects_.erase(std::next(table), objects_.lower_bound(at));
                    table->second.end = at;
                }
            }
        }
    }
    // How many bytes a step of the index is that is added to an address: `i * 0x2c + 0x747f6010`, `0x747f6010 + i * 0x2c`; 0 where nothing says.
    static std::uint32_t stride_beside(std::string_view text, const Number& n) {   // (small numbers: `literal` takes only what can be an address)
        static const Regex before(R"(\* (0x[0-9a-f]+|[0-9]+) \+ (?:\(\w+\))?$)"), after(R"(^ \+ \w+ \* (0x[0-9a-f]+|[0-9]+))");
        const auto number = [](std::string_view digits) {
            return (digits.starts_with("0x") ? text::parse_int<std::uint32_t>(digits.substr(2), 16) : text::parse_int<std::uint32_t>(digits, 10)).value_or(0);
        };
        const std::size_t from = n.at > 48 ? n.at - 48 : 0;
        if (const auto m = before.search(text.substr(from, n.at - from))) return number(m->group(1));
        if (const auto m = after.search(text.substr(std::min(n.at + n.length, text.size()), 64))) return number(m->group(1));
        return 0;
    }
    // A table of structures with a text in each: its first text has something else behind it, which was thought to be an object of its own. What is no whole number of
    // the steps its index takes is not all of it: that goes to the next name. (The types a viewer of Windows NT 4's Quick View can show, a number and a name in 44 bytes:
    // three bytes of VSMSW's MswOverlayId were left, and there was no viewer for what came after the first.)
    void join_entries(std::uint32_t start, std::uint32_t stride) {
        const auto table = objects_.find(start);
        if (stride < 2 || table == objects_.end() || (table->second.end - start) % stride == 0) return;
        std::uint32_t end = table->second.end;
        for (auto next = std::next(table); next != objects_.end() && next->first == end && !symbols_.contains(end); ++next) end = next->second.end;
        if (end - start < stride) return;
        objects_.erase(std::next(table), objects_.lower_bound(end));
        table->second.end = end;
    }
    // The address the program has that a number is a few bytes off: the next one, or the one before.
    std::optional<std::uint32_t> near_target(std::uint32_t at) const {
        const auto after = targets_.lower_bound(at);
        if (after != targets_.end() && *after - at <= 64 && block_of(*after) != nullptr && !is_loaders(*after)) return *after;
        if (after == targets_.begin() || at - *std::prev(after) > 64) return std::nullopt;
        const std::uint32_t before = *std::prev(after);
        return block_of(before) != nullptr && !is_loaders(before) ? std::optional<std::uint32_t>(before) : std::nullopt;
    }
    static std::string from_start(const Object& o, std::int64_t offset, std::uint32_t at) {
        const char* number = at > 0x7fffffffu ? "uint4" : "int4";
        if (offset == 0) return std::format("({}){}{}", number, o.array ? "" : "&", o.name);
        // (counted in bytes from the place, not from its number: Microsoft's C 10 to 11 stops with an internal error on `x = ((int)table + 8)`)
        return std::format("(({})((char *){}{} {} 0x{:x}))", number, o.array ? "" : "&", o.name, offset < 0 ? '-' : '+', offset < 0 ? -offset : offset);
    }

    // A text of one to three characters among the code, which by itself could be anything: at a whole number of four bytes as the linker puts them, and filled up
    // with zeros to the next one (the names `A` and `AE` of letters in Windows NT 4's T1INSTAL). Three are only one where nothing is run; what a table points at
    // is thought to be run, but no function begins with a letter or two and then two zeros. Four zeros before another text are an empty one (the letters T1INSTAL has
    // no name for).
    std::optional<Text> short_text_among_code(std::uint32_t at) {
        if (pointers_.contains(at) || at % 4 != 0 || !evidence_.is_code) return std::nullopt;
        if (std::ranges::none_of(image_.sections(), [&](const formats::pe::Section& s) {
                return s.is_code() && at >= base_ + s.virtual_address && at - base_ - s.virtual_address < s.raw_size;
            })) return std::nullopt;
        const auto held = image_.read_rva(at - base_, 4);
        if (!held || held->size() < 4) return std::nullopt;
        if (std::ranges::all_of(*held, [](std::uint8_t b) { return b == 0; })) {
            const auto next = image_.read_rva(at - base_ + 4, 2);
            const bool text_follows = next && next->size() == 2 && std::ranges::all_of(*next, [](std::uint8_t b) { return b >= 0x20 && b <= 0x7e; });
            return text_follows ? std::optional(Text{"", false}) : std::nullopt;
        }
        std::string text;
        for (const std::uint8_t byte : *held) {
            if (byte == 0) break;
            if (byte < 0x20 || byte > 0x7e) return std::nullopt;
            text += static_cast<char>(byte);
        }
        if (text.empty() || text.size() > 3 || (text.size() == 3 && evidence_.is_code(at)) || std::any_of(held->begin() + static_cast<std::ptrdiff_t>(text.size()), held->end(), [](std::uint8_t b) { return b != 0; })) return std::nullopt;
        return Text{text, false};
    }

    // The address of what is at `at`, as a number: `(int4)&g_Window`; nullopt where nothing is known there.
    std::optional<std::string> address_of(std::uint32_t at) {
        const char* number = at > 0x7fffffffu ? "uint4" : "int4";
        if (const auto f = functions_.find(at); f != functions_.end()) return std::format("({}){}", number, f->second);
        if (block_of(at) == nullptr) {   // (a text the linker put among the code)
            auto text = pointers_.empty() ? std::nullopt : string_at(at);
            if (!text || text->text.size() < 3) text = short_text_among_code(at);
            if (!text) return std::nullopt;
            return std::format("({}){}", number, quoted(text->text, text->wide));
        }
        if (is_loaders(at)) return std::nullopt;
        if (const auto text = text_at(at)) return std::format("({}){}", number, quoted(text->text, text->wide));
        const Object* o = object_at(at);
        if (o == nullptr || !o->wanted) {
            const auto text = pointers_.empty() ? std::nullopt : short_text_among_code(at);
            return text ? std::optional(std::format("({}){}", number, quoted(text->text, text->wide))) : std::nullopt;
        }
        return from_start(*o, static_cast<std::int64_t>(at) - static_cast<std::int64_t>(o->start), at);
    }

    void rewrite() {
        std::map<std::string, std::string, std::less<>> words;
        for (const Use& use : uses_) {
            const Object* o = object_at(use.address);
            if (o == nullptr) continue;
            const std::uint32_t offset = use.address - o->start;
            if (offset == 0 && use.type == o->type) {
                words[use.macro] = o->array ? o->name + "[0]" : o->name;
                continue;
            }
            if (use.times == 0) continue;
            if (offset % o->width == 0 && use.type == o->type) {
                words[use.macro] = std::format("{}[{}]", o->name, offset / o->width);
                continue;
            }
            const std::string name = names_.unused(offset == 0 ? std::format("{}_{}", o->name, label_of(use.type)) : std::format("{}_{:x}_{}", o->name, offset, label_of(use.type)));
            words[use.macro] = name;
            others_ += offset == 0 ? std::format("#define {} (*({} *)&{})\n", name, use.type, o->name)
                                   : std::format("#define {} (*({} *)((uint1 *)&{} + 0x{:x}))\n", name, use.type, o->name, offset);
        }
        for (auto& [name, text] : program_.texts) {
            std::vector<Edit> edits;
            std::string_view before;
            const std::vector<std::uint32_t> users = objects_in(text);
            for (const Token& t : tokens(text)) {
                const std::string_view last = before;
                before = t.text;
                if (!t.number) {
                    const Use* bound = bound_named_by_variable(text, t);
                    if (const auto end = bound != nullptr ? end_named_by_variable(*bound, users) : std::nullopt)
                        edits.push_back({t.at - 1, t.text.size() + 1, std::format("({} *){}", bound->type, from_start(*end->object, end->offset, end->object->start))});
                    else if (const auto to = words.find(t.text); to != words.end()) edits.push_back({t.at, t.text.size(), to->second});
                    else if (const auto place = end_named_by_function(text, t, users)) edits.push_back({t.at, t.text.size(), from_start(*place->object, place->offset, place->object->start)});
                    continue;
                }
                if (last == "case") continue;
                const auto n = number_at(text, t);
                if (!n || !(is_address(n->value) || far_up(n->value)))
                    if (const auto less = taken_away(text, t))
                        if (const auto to = functions_.contains(less->value) ? std::nullopt : address_of(less->value)) {
                            // (`a1 + -0x...` and `a1 - 0x...`: what is before the sign stays)
                            std::size_t sign = less->at;
                            const bool plus = text[sign] == '-' && sign >= 2 && text[sign - 1] == ' ' && text[sign - 2] == '+';
                            if (plus) sign -= 2;
                            edits.push_back({sign, less->at + less->length - sign, "- " + *to});
                            continue;
                        }
                if (!n) continue;
                const auto place = meant(text, *n, users);
                if (!place && !is_address(n->value) && !far_up(n->value)) continue;
                const auto to = place ? std::optional<std::string>(from_start(*place->object, place->offset, n->value)) : address_of(n->value);
                if (!to) continue;
                std::size_t length = n->length;
                // (the text the readable pass put beside the number: it is the argument now)
                const std::string_view rest = std::string_view(text).substr(n->at + length);
                if (to->find('"') != std::string::npos && rest.starts_with(" /* \"")) length += rest.find("*/") + 2;
                edits.push_back({n->at, length, *to});
            }
            if (!edits.empty()) text = edited(text, edits);
        }
    }

    // ---- the definitions --------------------------------------------------------------------------------------------------------------------------

    std::string declared(const Object& o) const {
        return std::format("{}{}{}{}", o.type, o.type.ends_with('*') ? "" : " ", o.name, o.array ? std::format("[{}]", o.size() / o.width) : std::string());
    }

    static double as_float(ByteView element) {
        if (element.size() == 4) {
            float narrow = 0;
            std::memcpy(&narrow, element.data(), 4);
            return narrow;
        }
        double value = 0;
        std::memcpy(&value, element.data(), 8);
        return value;
    }
    // Has C digits for every one of an object's floating-point numbers?
    bool all_finite(const Object& o) const {
        const ByteView held = held_in(o);
        for (std::size_t i = 0; i + o.width <= held.size(); i += o.width)
            if (!std::isfinite(as_float(held.subspan(i, o.width)))) return false;
        return true;
    }

    std::string number(const Object& o, ByteView element, std::uint32_t at) {
        std::uint64_t v = 0;
        for (std::size_t i = element.size(); i-- > 0;) v = v << 8 | element[i];
        if (o.type == "float4" || o.type == "float8") {
            if (v == 0) return "0";
            std::string s = std::format("{:.17g}", as_float(element));
            if (s.find_first_of(".e") == std::string::npos) s += ".0";
            return s;
        }
        const std::string cast = o.type.ends_with('*') ? "(" + o.type + ")" : std::string();
        if (o.width == 4 && (pointers_.contains(at) || (pointers_.empty() && functions_.contains(static_cast<std::uint32_t>(v))))) {
            const auto to = address_of(static_cast<std::uint32_t>(v));
            return cast + (to ? *to : std::format("0x{:x}", v));
        }
        if (v < 10) return cast + std::format("{}", v);
        return cast + (o.width == 8 ? std::format("0x{:x}ULL", v) : std::format("0x{:x}", v));
    }

    std::string definition(const Object& o) {
        ByteView held = held_in(o);
        while (!held.empty() && held.back() == 0) held = held.first(held.size() - 1);
        bool relocated = false;
        if (const auto first = pointers_.lower_bound(o.start); first != pointers_.end() && first->first < o.end) relocated = true;
        if (held.empty() && !relocated) return declared(o) + ";";
        held = held_in(o);
        if (o.type == "char" && o.array && is_text(held)) {
            std::string_view text(reinterpret_cast<const char*>(held.data()), held.size());
            while (text.ends_with('\0')) text.remove_suffix(1);
            return std::format("{} = {};", declared(o), quoted(text, false));
        }
        if (o.type == "uint2" && o.array)
            if (const auto text = wide_text(o)) return std::format("{} = {};", declared(o), quoted(*text, true));
        std::vector<std::string> values;
        std::size_t used = 0;   // (zeros at the end are C's own)
        for (std::size_t i = 0; i < o.size() / o.width; ++i) {
            const std::size_t from = i * o.width;
            Bytes element(o.width, 0);
            for (std::size_t k = 0; k < o.width && from + k < held.size(); ++k) element[k] = held[from + k];
            if (from >= held.size()) break;
            auto value = number(o, element, o.start + static_cast<std::uint32_t>(from));
            if (value != "0") used = i + 1;
            values.push_back(std::move(value));
        }
        values.resize(std::max<std::size_t>(used, 1));
        if (!o.array) return std::format("{} = {};", declared(o), values.front());
        std::string out = declared(o) + " = {";
        std::size_t column = 1000;
        for (const std::string& v : values) {
            if (column + v.size() > 110) {
                out += "\n    ";
                column = 0;
            }
            out += v + ", ";
            column += v.size() + 2;
        }
        while (out.ends_with(' ') || out.ends_with(',')) out.pop_back();
        return out + "\n};";
    }

    void define() {
        std::string externs, text;
        for (auto& [at, o] : objects_) {
            if (!o.wanted) continue;
            externs += "extern " + declared(o) + ";\n";
            made_.defined.push_back({o.start, static_cast<std::uint32_t>(o.size()), o.name, definition(o) + "\n"});
            text += made_.defined.back().definition;
            ++made_.variables;
        }
        if (made_.variables == 0) return;
        program_.header += "\n/* the program's variables and tables */\n" + externs + others_;
        made_.data_file = std::move(text);
    }

    Program& program_;
    const Evidence& evidence_;
    const formats::pe::Image& image_;
    Names& names_;
    Made& made_;
    std::uint32_t base_ = 0;
    std::vector<Block> blocks_;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> loaders_;
    std::map<std::uint32_t, std::uint32_t> pointers_;   // where the program holds an address -> the address
    std::set<std::uint32_t> targets_;
    std::map<std::uint32_t, std::string> functions_;
    std::map<std::string, std::uint32_t, std::less<>> function_at_;
    std::vector<Use> uses_;
    std::map<std::string, std::size_t, std::less<>> use_of_;
    std::map<std::uint32_t, std::uint32_t> steps_;   // {address: the longest step an index added to it takes}
    std::set<std::uint32_t> referred_, used_as_data_;
    std::map<std::uint32_t, std::vector<std::string>> users_;
    std::map<std::uint32_t, std::set<std::string>> passed_;
    std::map<std::uint32_t, std::string> symbols_;
    std::map<std::uint32_t, Object> objects_;
    std::string others_;   // the header's names for a place read as another type
};

}  // namespace

void name_data(Program& program, const Evidence& evidence, Names& names, Made& made) { DataNamer(program, evidence, names, made).run(); }

}  // namespace cb::source::plain_names::internal
