// source/assembly_parts.cpp -- a program's assembly files, cut out of its listing (see the header).
#include "source/assembly_parts.hpp"

#include <algorithm>
#include <format>

#include "core/error.hpp"
#include "core/regex.hpp"
#include "core/text.hpp"
#include "source/x86_dialect.hpp"

namespace cb::source::assembly_parts {

namespace {

// The address in a label of the listing (L801382d4, D80140d58); nullopt for another word.
std::optional<Va> address_in(std::string_view word) {
    if (word.size() < 2 || (word.front() != 'L' && word.front() != 'D')) return std::nullopt;
    if (!std::ranges::all_of(word.substr(1), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); })) return std::nullopt;
    return text::parse_int<Va>(word.substr(1), 16);
}

// The linker's name as C has it: _KeBugCheck@4 and @KfLowerIrql@4 without what says how they are called.
std::string_view without_decoration(std::string_view name) {
    if (!name.empty() && (name.front() == '_' || name.front() == '@')) name.remove_prefix(1);
    const std::size_t at = name.rfind('@');
    if (at != std::string_view::npos && at + 1 < name.size() && std::ranges::all_of(name.substr(at + 1), [](char c) { return c >= '0' && c <= '9'; })) name = name.substr(0, at);
    return name;
}

// The spans by address, without those that lie within another (a symbol file lists a section's groups beside it).
std::vector<std::pair<Va, Va>> whole_spans(const File& file) {
    std::vector<std::pair<Va, Va>> all;
    for (const auto& [at, size] : file.spans) all.emplace_back(at, at + size);
    std::ranges::sort(all, [](const auto& a, const auto& b) { return a.first != b.first ? a.first < b.first : a.second > b.second; });
    std::vector<std::pair<Va, Va>> out;
    for (const auto& s : all)
        if (out.empty() || s.second > out.back().second) out.push_back(s);
    return out;
}

// What a file calls each address: its own places and everyone else's.
class Spelling {
public:
    Spelling(const Names& names, std::vector<std::pair<Va, Va>> spans) : names_(names), spans_(std::move(spans)) {
        std::set<Va> own;
        const auto add_own = [&](const auto& all) {
            for (const auto& [from, to] : spans_)
                for (auto it = all.lower_bound(from); it != all.end() && it->first < to; ++it) own.insert(it->first);
        };
        add_own(names_.linker);
        add_own(names_.functions);
        for (const Variable& v : names_.variables)
            if (inside(v.start)) own.insert(v.start);
        // (MASM keeps one name for one place of a file: a procedure's own labels may have had the same in two of them. What others see keeps its name)
        std::set<std::string> used;
        for (const bool seen_by_others : {true, false})
            for (const Va at : own) {
                if (is_shared(at) != seen_by_others) continue;
                const std::string name = said(at);
                std::string free = name;
                for (int k = 2; !used.insert(text::lower(free)).second; ++k) free = std::format("{}_{}", name, k);
                own_.emplace(at, std::move(free));
            }
    }

    bool inside(Va at) const {
        return std::ranges::any_of(spans_, [&](const auto& s) { return s.first <= at && at < s.second; });
    }
    const std::string* own(Va at) const {
        const auto found = own_.find(at);
        return found == own_.end() ? nullptr : &found->second;
    }
    // The names of its own that others see; a place the C calls otherwise than the linker did has both.
    std::vector<std::pair<Va, std::string>> shared() const {
        std::vector<std::pair<Va, std::string>> out;
        for (const auto& [at, name] : own_)
            if (is_shared(at)) out.emplace_back(at, name);
        return out;
    }
    std::optional<std::string> also(Va at) const {
        const std::optional<std::string> c = in_c(at);
        const std::string* mine = own(at);
        if (!c || mine == nullptr || is_as_c_has_it(at, *mine, *c)) return std::nullopt;
        return "_" + *c;
    }

    // An address outside the file; nullopt when nothing is known there.
    std::optional<std::string> other(Va at, bool code) {
        std::string name;
        Va start = at;
        const auto linked = names_.linker.find(at);
        const bool by_hand = std::ranges::any_of(names_.assembly, [&](const auto& s) { return s.first <= at && at < s.second; });
        if (linked != names_.linker.end() && by_hand) {
            name = as_a_name(linked->second);   // (it has both names there)
        } else if (const std::optional<std::string> c = in_c(at); c && !(linked != names_.linker.end() && is_as_c_has_it(at, linked->second, *c))) {
            name = "_" + *c;
        } else if (linked != names_.linker.end()) {
            name = as_a_name(linked->second);
        } else if (const Variable* v = variable_over(at)) {
            start = v->start;
            const auto its = names_.linker.find(start);
            name = its != names_.linker.end() && (by_hand || is_as_c_has_it(start, its->second, v->name)) ? as_a_name(its->second) : "_" + v->name;
        } else if (const auto after = names_.linker.upper_bound(at); after != names_.linker.begin()) {
            start = std::prev(after)->first;
            name = as_a_name(std::prev(after)->second);
        } else {
            return std::nullopt;
        }
        outside_.emplace(name, code);
        return start == at ? name : std::format("{}+{}", name, at - start);
    }
    const std::map<std::string, bool>& outside() const { return outside_; }   // (name, it is code)

private:
    // Is this linker's name what a C compiler makes of the C's name? A function's says how it is called too: _f, _f@8 or @f@8.
    bool is_as_c_has_it(Va at, std::string_view linker, std::string_view c) const {
        return names_.functions.contains(at) ? (linker.starts_with('_') || linker.starts_with('@')) && without_decoration(linker) == c : linker.starts_with('_') && linker.substr(1) == c;
    }
    const Variable* variable_over(Va at) const {
        const auto after = std::ranges::upper_bound(names_.variables, at, {}, &Variable::start);
        if (after == names_.variables.begin()) return nullptr;
        const Variable& v = *std::prev(after);
        return at < v.start + v.size ? &v : nullptr;
    }
    std::optional<std::string> in_c(Va at) const {
        if (const auto f = names_.functions.find(at); f != names_.functions.end()) return f->second;
        const Variable* v = variable_over(at);
        return v != nullptr && v->start == at ? std::optional(v->name) : std::nullopt;
    }
    bool is_shared(Va at) const { return names_.shared.contains(at) || in_c(at).has_value(); }
    std::string said(Va at) const {
        const auto linked = names_.linker.find(at);
        return linked != names_.linker.end() ? as_a_name(linked->second) : "_" + *in_c(at);
    }
    // (the kernel's cpu.asm has labels dr4 and dr5: registers here)
    static std::string as_a_name(std::string name) {
        static const Regex reg(R"(^(?:e?[abcd]x|[abcd][hl]|e?[sd]i|e?[sb]p|[cdefgs]s|[cdt]r[0-7]|st)$)");
        return reg.search(text::lower(name)) ? name + "_" : name;
    }

    const Names& names_;
    std::vector<std::pair<Va, Va>> spans_;
    std::map<Va, std::string> own_;
    std::map<std::string, bool> outside_;
};

const Regex& words() {
    static const Regex word(R"([A-Za-z_@?$][\w@?$]*)");
    return word;
}

// Each word of a line but those of its comment and of what stands in quotes, as `spell` has it (nullopt: as it is).
template <class Spell>
std::string respelled(std::string_view line, Spell spell) {
    std::string out;
    std::size_t at = 0;
    words().for_each_match(line, [&](const RegexMatch& m) {
        const auto from = static_cast<std::size_t>(m.group(0).data() - line.data());
        if (from < at) return true;
        const std::string_view before = line.substr(0, from);
        if (before.find(';') != std::string_view::npos || std::ranges::count(before, '\'') % 2 != 0) return true;
        if (from != 0 && line[from - 1] >= '0' && line[from - 1] <= '9') return true;   // (the end of a number: 0FFh)
        if (const std::optional<std::string> word = spell(m.group(0))) {
            out.append(line.substr(at, from - at)).append(*word);
            at = from + m.group(0).size();
        }
        return true;
    });
    out.append(line.substr(at));
    return out;
}

// A line of x86_dialect's as Microsoft's own assembler takes it (6.11): the size of what a pointer of a segment, a far jump or a table's place is read from,
// which x86asm takes unsaid; an address that is a number is in a segment; and what it has no form for is bytes.
std::string for_masm(std::string_view line) {
    struct Rule {
        Regex what;
        std::string_view with;
    };
    static const std::vector<Rule> rules = [] {
        std::vector<Rule> out;
        const std::string place = R"(((?:[cdefgs]s:)?\[))";
        out.push_back({Regex(R"(^( *l[defgs]s (?:ax|bx|cx|dx|si|di|bp|sp), ))" + place), "$1dword ptr $2"});
        out.push_back({Regex(R"(^( *l[defgs]s e\w\w, ))" + place), "$1fword ptr $2"});
        out.push_back({Regex(R"(^( *[ls][gi]dt ))" + place), "$1fword ptr $2"});
        out.push_back({Regex(R"(^( *(?:call|jmp) ))" + place), "$1dword ptr $2"});
        out.push_back({Regex(R"(^( *[^;':]*)(\[0?[0-9a-f]+h?\]))"), "$1ds:$2"});
        out.push_back({Regex(R"(^( *)int3\b)"), "$1int 3"});
        return out;
    }();
    static const Regex of_system(R"(^( *)(str|sldt|smsw) e(ax|cx|dx|bx|sp|bp|si|di)$)");
    static constexpr std::string_view kRegisters = "ax cx dx bx sp bp si di";
    std::string out = of_system.replace_all(line, [](const RegexMatch& m) {
        const auto n = static_cast<unsigned>(kRegisters.find(m.group(3)) / 3);
        const unsigned form = m.group(2) == "str" ? 0xC8 : m.group(2) == "sldt" ? 0xC0 : 0xE0;
        return std::format("{}db 00Fh, {}, 0{:02X}h   ; {} e{}", m.group(1), m.group(2) == "smsw" ? "001h" : "000h", form + n, m.group(2), m.group(3));
    });
    for (const Rule& rule : rules) out = rule.what.replace_all(out, rule.with);
    return out;
}

}  // namespace

std::set<Va> marks(std::span<const File> files, const std::map<Va, std::string>& linker) {
    std::set<Va> out;
    for (const File& file : files)
        for (const auto& [at, size] : file.spans) {
            out.insert({at, at + size});
            for (auto name = linker.lower_bound(at); name != linker.end() && name->first < at + size; ++name) out.insert(name->first);
        }
    return out;
}

Listing::Listing(std::string_view nasm) : text_(nasm) {
    for (std::string_view line : text::split(text_, '\n')) {
        if (line.ends_with('\r')) line.remove_suffix(1);
        if (macros_ == 0 && line.starts_with("section ")) macros_ = lines_.size();
        if (line.ends_with(':'))
            if (const auto at = address_in(line.substr(0, line.size() - 1))) at_.emplace(*at, lines_.size());
        lines_.push_back(line);
    }
}

std::optional<std::span<const std::string_view>> Listing::between(Va from, Va to) const {
    const auto first = at_.find(from), last = at_.find(to);
    if (first == at_.end() || last == at_.end() || last->second < first->second) return std::nullopt;
    return std::span(lines_).subspan(first->second, last->second - first->second);
}

Cut cut(const Listing& listing, const File& file, const Names& names) {
    const std::vector<std::pair<Va, Va>> spans = whole_spans(file);
    // the file alone as NASM has it, and every place outside it that it names where it really is: the distances are the original's, and each instruction can be checked
    std::string source, held;
    for (const std::string_view line : listing.macros()) source.append(line).append("\n");
    std::set<std::string, std::less<>> defined;
    std::map<Va, std::string> named;
    for (std::size_t k = 0; k < spans.size(); ++k) {
        const auto lines = listing.between(spans[k].first, spans[k].second);
        if (!lines) return {"", std::format("nothing begins or ends at {:x} or {:x}", spans[k].first, spans[k].second)};
        held += std::format("section part{} progbits align=1 vstart=0x{:x}\n", k, spans[k].first);
        for (const std::string_view line : *lines) {
            if (line.starts_with("section ")) return {"", "it lies in two sections"};
            held.append(line).append("\n");
            if (const std::size_t colon = line.find(':'); colon != std::string_view::npos && !line.starts_with(' ')) defined.emplace(line.substr(0, colon));
            if (const auto parts = text::split_ws(line); parts.size() > 2 && parts[1] == "equ") defined.emplace(parts[0]);
            bool image = false;
            (void)respelled(line, [&](std::string_view word) -> std::optional<std::string> {
                image = image || word == "IMAGE";
                if (const auto at = address_in(word)) named.emplace(*at, word);
                else if (const auto slot = names.imports.find(std::string(word)); slot != names.imports.end()) named.emplace(slot->second, word);
                return std::nullopt;
            });
            if (image) return {"", "it counts from where the program is loaded"};
        }
    }
    std::erase_if(named, [&](const auto& n) { return defined.contains(n.second); });
    source += held;
    if (!named.empty()) {
        source += std::format("section outside nobits vstart=0x{:x}\n", named.begin()->first);
        Va at = named.begin()->first;
        for (const auto& [place, label] : named) {
            if (place > at) source += std::format("    resb 0x{:x}\n", place - at);
            source += label + ":\n";
            at = place;
        }
        source += "    resb 1\n";
    }
    x86_dialect::Printed masm;
    try {
        masm = x86_dialect::to_masm(source);
    } catch (const Error& e) {
        return {"", e.what()};
    }
    if (!masm.verified) return {"", masm.note};

    Spelling spelling(names, spans);
    std::string body, unknown;
    bool in_part = false;
    std::set<Va> here;   // the places that have their label
    for (std::string_view line : text::split(masm.text, '\n')) {
        if (line.ends_with('\r')) line.remove_suffix(1);
        const std::vector<std::string_view> parts = text::split_ws(line);
        if (parts.size() > 1 && parts[1] == "segment") {
            in_part = parts[0].starts_with("part");
            continue;
        }
        if (parts.size() > 1 && parts[1] == "ends") in_part = false;
        if (!in_part || (!parts.empty() && parts[0] == "org")) continue;
        if (line.ends_with(':'))
            if (const auto at = address_in(line.substr(0, line.size() - 1)))
                if (const std::string* mine = spelling.own(*at)) {
                    body += "\n" + *mine + ":\n";
                    here.insert(*at);
                    if (const auto also = spelling.also(*at)) body += *also + ":\n";
                    continue;
                }
        // (a jump kept as its bytes, where the assembler would choose a shorter form: in words again, as what lies between may have another length)
        static const Regex jump_in_bytes(R"(^( *)db .*; ((?:j\w+|call|loop\w*) (?:near ptr |near |short )?[A-Za-z_]\w*)$)");
        static const Regex short_jump(R"(^ *j\w+ short ([A-Za-z_]\w*))");
        std::string again = jump_in_bytes.replace_all(line, "$1$2");
        if (const auto m = short_jump.search(again))
            if (const auto at = address_in(m->group(1)); at && !spelling.inside(*at)) again.replace(again.find(" short "), 7, " near ptr ");   // (elsewhere, it may be farther)
        line = again;
        if (const std::size_t code = line.find_first_not_of(' '); code != std::string_view::npos && line.substr(0, line.find(';')).find("db ") == code && line.find("; ") != std::string_view::npos) {
            // (an instruction as its bytes: what is beside it may name a place, which the bytes reach only from where they were)
            bool reaches = false;
            (void)respelled(line.substr(line.find(';') + 1), [&](std::string_view word) -> std::optional<std::string> {
                const auto at = address_in(word);
                reaches = reaches || at || names.imports.contains(std::string(word));
                return std::nullopt;
            });
            if (reaches) return {"", "no words in this assembler: " + std::string(line.substr(line.find("; ") + 2))};
        }
        static const Regex far_jump(R"(\b(j\w+|call) near (?!ptr\b))");
        body += respelled(far_jump.replace_all(for_masm(line), "$1 near ptr "), [&](std::string_view word) -> std::optional<std::string> {
            auto at = address_in(word);
            if (const auto slot = names.imports.find(std::string(word)); slot != names.imports.end()) at = slot->second;
            if (!at) return std::nullopt;
            if (const std::string* mine = spelling.own(*at)) return *mine;
            if (spelling.inside(*at)) return std::nullopt;
            std::optional<std::string> name = spelling.other(*at, word.front() == 'L');
            if (!name) unknown = word;
            return name;
        }) + "\n";
    }
    if (!unknown.empty()) return {"", unknown + " has no name"};

    std::string out = std::format("; {} -- a file of {} that was assembly, by the program's debug information; ml /c /coff\n\n        .586p\n        .model flat\n        option casemap:none\n        assume fs:nothing, gs:nothing\n\n", file.name, names.program);
    for (const auto& [at, name] : spelling.shared()) {
        if (!here.contains(at)) continue;
        out += "        public " + name + "\n";
        if (const auto also = spelling.also(at)) out += "        public " + *also + "\n";
    }
    out += "\n";
    for (const auto& [name, code] : spelling.outside()) out += std::format("        extrn {}:{}\n", name, code ? "near" : "byte");
    return {out + "\n        .code\n" + body + "\n        end\n", ""};
}

}  // namespace cb::source::assembly_parts
