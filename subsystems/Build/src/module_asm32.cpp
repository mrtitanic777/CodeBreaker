// build/module_asm32.cpp -- the functions of a 32-bit module that C does not say, linked as the module's own instructions.
//
// The whole module is known as assembly that gives the original's bytes back (source/pe_writer; Services::assembly32). The functions a build cannot
// make from C are cut out of it, everything they name outside themselves said as the symbol the rest of the build knows it by: another function as
// its C declaration decorates it, a place of the data as its object and a distance, an import as the slot the loader would fill.

#include <algorithm>
#include <array>
#include <cctype>
#include <format>

#include "build/module_internal.hpp"
#include "core/fs.hpp"
#include "core/regex.hpp"
#include "core/text.hpp"
#include "toolchain/x86asm/x86asm.hpp"

namespace cb::build::module::internal {

namespace {

bool word_byte(char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_'; }

// `L7fcb1010`, `D7fcb3000`: a label of the listing, by the address it stands at.
std::optional<std::uint64_t> label_address(std::string_view word) {
    if (word.size() < 5 || word.size() > 9 || (word[0] != 'L' && word[0] != 'D')) return std::nullopt;
    for (const char c : word.substr(1))
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return std::nullopt;
    return text::parse_int<std::uint64_t>(word.substr(1), 16);
}

// Each identifier of an instruction's text (not of its comment, nor of a quoted text), given to `f`; what `f` returns is put in its place.
template <class F>
std::string each_word(std::string_view line, F f) {
    std::string out;
    std::size_t i = 0;
    char quote = 0;
    while (i < line.size()) {
        const char c = line[i];
        if (quote == 0 && c == ';') return out + std::string(line.substr(i));
        if (c == '\'' || c == '"') quote = quote == 0 ? c : quote == c ? '\0' : quote;
        if (quote != 0 || !word_byte(c)) {
            out += c;
            ++i;
            continue;
        }
        std::size_t j = i;
        while (j < line.size() && (word_byte(line[j]) || line[j] == '?' || line[j] == '@' || line[j] == '$')) ++j;   // (`__imp_??3@YAXPAX@Z`)
        const std::string_view word = line.substr(i, j - i);
        out += std::isdigit(static_cast<unsigned char>(c)) != 0 ? std::string(word) : f(word);
        i = j;
    }
    return out;
}

std::string_view mnemonic_of(std::string_view line) {
    line = text::trim(line);
    return line.substr(0, line.find(' '));
}

// A call or a jump the listing gives as its five bytes (what it goes to has no label there, being read as data): their distance is right only where
// the original has them. -> `call` or `jmp near`, and where it goes.
std::optional<std::pair<std::string_view, std::uint64_t>> call_in_bytes(const Assembly32::Line& line) {
    const std::string_view text = text::trim(std::string_view(line.text).substr(0, line.text.find(';')));
    if (!text.starts_with("db 0xe8,") && !text.starts_with("db 0xe9,")) return std::nullopt;
    const std::vector<std::string_view> bytes = text::split(text.substr(3), ',');
    if (bytes.size() != 5) return std::nullopt;
    std::uint32_t distance = 0;
    for (std::size_t i = 1; i < 5; ++i) {
        const auto b = text::parse_int<std::uint32_t>(text::trim(bytes[i]).substr(2), 16);
        if (!b) return std::nullopt;
        distance |= *b << (8 * (i - 1));
    }
    return std::pair{text[6] == '8' ? std::string_view("call") : std::string_view("jmp near"),
                     static_cast<std::uint64_t>(static_cast<std::uint32_t>(line.at + 5 + distance))};
}

}  // namespace

Pieces32::Pieces32(Assembly32 listing, std::vector<std::uint64_t> starts, Read bytes)
    : listing_(std::move(listing)), starts_(std::move(starts)), bytes_(std::move(bytes)) {
    std::ranges::sort(starts_);
    for (std::size_t i = 0; i < listing_.lines.size(); ++i) {
        Assembly32::Line& line = listing_.lines[i];
        if (line.label) at_.try_emplace(line.at, i);
        else if (const auto call = call_in_bytes(line); call && std::ranges::binary_search(starts_, call->second)) line.text = std::format("    {} L{:x}", call->first, call->second);
    }
    set_apart();
}

// Microsoft moved what a program seldom does behind all of its functions (OLEAUT32: `je` to 380 pieces behind the last one, each going back by a `jmp`).
// By its place such a piece is the last function's, and 240 functions were refused for going on into that one. It is a piece of its own, and of whoever
// goes to it. A place the function around it never reaches, behind an instruction that does not go on, which another function goes to, is the first of them;
// from there on each place something goes to, behind such an instruction, is another.
void Pieces32::set_apart() {
    const auto goes_on = [](std::string_view m) { return m != "jmp" && !m.starts_with("ret") && !m.starts_with("iret") && m != "int3"; };
    const auto is_data = [](std::string_view m) { return m == "dd" || m == "dw"; };
    std::map<std::uint64_t, std::set<std::uint64_t>> from;   // {a place: the functions that jump there}
    for (const std::uint64_t start : starts_) {
        const auto [first, end] = lines(start);
        for (std::size_t i = first; i < end; ++i) {
            const Assembly32::Line& line = listing_.lines[i];
            if (line.label || !mnemonic_of(line.text).starts_with('j') || line.text.find('[') != std::string::npos) continue;
            (void)each_word(line.text, [&](std::string_view w) {
                if (const auto a = label_address(w)) from[*a].insert(start);
                return std::string(w);
            });
        }
    }
    std::vector<std::uint64_t> found;
    for (const std::uint64_t start : starts_) {
        const auto [first, end] = lines(start);
        const auto inside = [&, first = first, end = end](std::uint64_t a) {
            const auto it = at_.find(a);
            return it != at_.end() && it->second >= first && it->second < end ? std::optional<std::size_t>(it->second) : std::nullopt;
        };
        const auto others = [&](std::uint64_t a) {
            const auto it = from.find(a);
            return it != from.end() && (it->second.size() > 1 || !it->second.contains(start));
        };
        bool any = false;
        for (std::size_t i = first + 1; i < end && !any; ++i) any = listing_.lines[i].label && listing_.lines[i].at != start && others(listing_.lines[i].at);
        if (!any) continue;
        std::set<std::size_t> seen;   // the lines the function itself reaches; whatever a reached line names inside it is reached too, a table's cases with it
        for (std::vector<std::size_t> left{first}; !left.empty();) {
            std::size_t i = left.back();
            left.pop_back();
            for (; i < end && seen.insert(i).second; ++i) {
                const Assembly32::Line& line = listing_.lines[i];
                if (line.label) continue;
                (void)each_word(line.text, [&](std::string_view w) {
                    if (const auto a = label_address(w))
                        if (const auto there = inside(*a)) left.push_back(*there);
                    return std::string(w);
                });
                if (!goes_on(mnemonic_of(line.text))) break;
            }
        }
        bool apart = false;
        std::string_view before;
        for (std::size_t i = first; i < end; ++i) {
            const Assembly32::Line& line = listing_.lines[i];
            if (!line.label) {
                before = mnemonic_of(line.text);
                continue;
            }
            if (line.at == start || line.text[0] != 'L' || before.empty() || goes_on(before) || is_data(before)) continue;
            if (!apart && (seen.contains(i) || !others(line.at))) continue;
            if (apart && !from.contains(line.at) && !seen.contains(i)) continue;
            apart = true;
            found.push_back(line.at);
        }
    }
    std::ranges::sort(found);
    found.erase(std::ranges::unique(found).begin(), found.end());
    apart_.insert(found.begin(), found.end());
    starts_.insert(starts_.end(), found.begin(), found.end());
    std::ranges::sort(starts_);
}

std::vector<Assembly32::Line> Pieces32::whole(std::uint64_t start) const {
    std::vector<Assembly32::Line> out;
    std::set<std::uint64_t> taken{start};
    for (std::vector<std::uint64_t> left{start}; !left.empty();) {
        const auto [first, end] = lines(left.back());
        left.pop_back();
        for (std::size_t i = first; i < end; ++i) {
            out.push_back(listing_.lines[i]);
            if (apart_.empty() || listing_.lines[i].label) continue;
            (void)each_word(listing_.lines[i].text, [&](std::string_view w) {
                if (const auto a = label_address(w)) {
                    const auto in = holder(*a);
                    if (in && apart_.contains(*in) && taken.insert(*in).second) left.push_back(*in);
                }
                return std::string(w);
            });
        }
    }
    return out;
}

bool Pieces32::in_table(std::uint64_t a) const {
    // (the last line at or before it that is not a label: a `dd` or a `db` without the comment an instruction's bytes carry)
    auto line = std::ranges::upper_bound(listing_.lines, a, {}, &Assembly32::Line::at);
    while (line != listing_.lines.begin()) {
        --line;
        if (line->label) continue;
        const std::string_view text = text::trim(line->text);
        return text.starts_with("dd ") || (text.starts_with("db ") && text.find(';') == std::string_view::npos);
    }
    return false;
}

std::vector<std::uint64_t> Pieces32::code_after_data() const {
    std::vector<std::uint64_t> out;
    bool data = false;
    for (const Assembly32::Line& line : listing_.lines) {
        if (!line.label) continue;
        if (data && line.text[0] == 'L') out.push_back(line.at);
        data = line.text[0] == 'D';
    }
    return out;
}

std::optional<std::uint64_t> Pieces32::holder(std::uint64_t address) const {
    const auto it = std::ranges::upper_bound(starts_, address);
    if (it == starts_.begin()) return std::nullopt;
    const auto first = at_.find(*std::prev(it));
    if (first == at_.end() || listing_.lines[first->second].section != section(address)) return std::nullopt;
    return *std::prev(it);
}

int Pieces32::section(std::uint64_t address) const {
    const auto it = at_.upper_bound(address);
    return it == at_.begin() ? -1 : listing_.lines[std::prev(it)->second].section;
}

std::pair<std::size_t, std::size_t> Pieces32::lines(std::uint64_t start) const {
    const auto first = at_.find(start);
    if (first == at_.end()) return {0, 0};
    const auto next = std::ranges::upper_bound(starts_, start);
    std::size_t end = first->second;
    while (end < listing_.lines.size() && listing_.lines[end].section == listing_.lines[first->second].section &&
           (next == starts_.end() || listing_.lines[end].at < *next))
        ++end;
    return {first->second, end};
}

// `mov edx, table / .. / add edx, 18h / cmp edx, end / jb`: `end` is where the next function began in the original (or, with a loop that walks a field in
// the middle of the elements, some bytes into it), and here that function is somewhere else (MSJAVA's table of classes ran on into code).
void Pieces32::table_ends(std::size_t first, std::size_t end, Uses& out) const {
    static constexpr std::uint64_t kPast = 0x40;   // (how far into an element the walked field is)
    std::map<std::uint64_t, std::uint64_t> tables;   // {where instructions go on behind a table the function names: the table}
    const auto each_label = [&](const Assembly32::Line& line, const auto& f) {
        (void)each_word(line.text, [&](std::string_view w) {
            if (const auto a = label_address(w)) f(*a, w);
            return std::string(w);
        });
    };
    for (std::size_t i = first; i < end; ++i) {
        if (listing_.lines[i].label) continue;
        each_label(listing_.lines[i], [&](std::uint64_t a, std::string_view w) {
            if (w[0] != 'D') return;
            auto it = at_.find(a);
            if (it == at_.end()) return;
            const int in = listing_.lines[it->second].section;
            while (it != at_.end() && listing_.lines[it->second].text[0] == 'D' && listing_.lines[it->second].section == in) ++it;
            if (it != at_.end() && listing_.lines[it->second].section == in) tables.try_emplace(it->first, a);
        });
    }
    for (std::size_t i = first; i < end && !tables.empty(); ++i) {
        const Assembly32::Line& line = listing_.lines[i];
        if (line.label || mnemonic_of(line.text) != "cmp") continue;
        each_label(line, [&](std::uint64_t a, std::string_view w) {
            const std::size_t at = line.text.rfind(w);
            if (w[0] != 'L' || line.text.find(']', at) != std::string::npos || (a >= listing_.lines[first].at && end < listing_.lines.size() && a < listing_.lines[end].at)) return;
            std::uint64_t place = a;
            if (at + w.size() < line.text.size() && line.text[at + w.size()] == '+') place += std::strtoull(line.text.c_str() + at + w.size() + 1, nullptr, 0);
            const auto behind = tables.upper_bound(place);
            if (behind == tables.begin() || place - std::prev(behind)->first >= kPast) return;
            out.ends[a] = std::prev(behind)->second;
            out.past.insert(place);
        });
    }
}

// What becomes of the value each function it calls leaves in EAX: read before another is put there, or left there as this one ends. Both ways of a
// conditional jump are followed. An instruction that names EAX and does not begin by replacing the whole of it counts as reading it.
void Pieces32::values_read(const std::vector<Assembly32::Line>& body, Uses& out) const {
    static const Regex names(R"(\b(?:eax|ax|al|ah)\b)"), replaces(R"(^(?:(?:mov\w*|lea|imul)\s+eax,|pop\s+eax\b|(?:xor|sub)_?\s+eax,\s*eax\b|or\s+eax,\s*(?:-1|0xffffffff)\b))"), itself(R"(^(?:xor|sub)_?\s+eax,\s*eax\b)");
    static const std::set<std::string_view> takes{"cdq", "cwd", "cwde", "cbw", "mul", "div", "idiv", "stosb", "stosw", "stosd", "scasb", "scasw", "scasd", "sahf", "lahf", "pushad", "pushal", "xlatb", "out", "cmpxchg", "db"};
    // The instruction of a line: written, or in the comment beside its bytes. Empty: data.
    const auto instruction = [](const Assembly32::Line& line) {
        const std::string_view text = text::trim(line.text);
        if (!text.starts_with("db ")) return text.starts_with("dd ") || text.starts_with("dw ") ? std::string_view() : text;
        const std::size_t comment = text.find("; ");
        return comment == std::string_view::npos ? std::string_view() : text::trim(text.substr(comment + 2));
    };
    const auto target_of = [](std::string_view operands) {
        for (const std::string_view distance : {std::string_view("near "), std::string_view("short ")})
            if (operands.starts_with(distance)) operands.remove_prefix(distance.size());
        return label_address(operands);
    };
    const std::size_t end = body.size();
    std::map<std::uint64_t, std::size_t> at;   // its labels
    for (std::size_t i = 0; i < end; ++i)
        if (body[i].label) at.try_emplace(body[i].at, i);
    for (std::size_t k = 0; k < end; ++k) {
        if (body[k].label) continue;
        const std::string_view call = instruction(body[k]);
        const std::string_view m = mnemonic_of(call);
        if (m != "call" && m != "jmp") continue;
        const auto called = target_of(text::trim(call.substr(m.size())));
        if (!called || !std::ranges::binary_search(starts_, *called)) continue;
        if (m == "jmp") {
            out.leaves.insert(*called);
            continue;
        }
        std::set<std::size_t> seen;
        for (std::vector<std::size_t> left{k + 1}; !left.empty();) {
            std::size_t i = left.back();
            left.pop_back();
            for (;; ++i) {
                if (i >= end) {   // (it runs on into the next function)
                    out.leaves.insert(*called);
                    break;
                }
                if (body[i].label) continue;
                if (!seen.insert(i).second) break;
                const std::string_view text = instruction(body[i]);
                const std::string_view what = mnemonic_of(text);
                if (text.starts_with("ret")) {
                    out.leaves.insert(*called);
                    break;
                }
                if (text.empty() || what == "int3") break;
                const std::string_view operands = text::trim(text.substr(std::min(text.size(), what.size())));
                if (replaces.test(text)) {
                    const std::size_t comma = operands.find(',');
                    if (comma != std::string_view::npos && !itself.test(text) && names.test(operands.substr(comma))) out.reads.insert(*called);
                    break;
                }
                if (names.test(operands) || takes.contains(what) || what.starts_with("rep") || (what == "imul" && operands.find(',') == std::string_view::npos)) {
                    out.reads.insert(*called);
                    break;
                }
                if (what == "call" || what.starts_with("lods")) break;
                if (what[0] != 'j' && !what.starts_with("loop")) continue;
                const auto to = target_of(operands);
                const auto there = to ? at.find(*to) : at.end();
                if (there != at.end()) left.push_back(there->second);
                else if (to) out.leaves.insert(*called);
                else out.reads.insert(*called);   // (through a table: any of its cases)
                if (what == "jmp") break;
            }
        }
    }
}

// `jmp L / L: fstp st0 / fstp st0 / fld1 / ret`, one of the ways out of the C library's pow: with nothing of its own on that stack yet. Followed up to the
// first call (what that leaves there is not known), straight on over the conditional jumps.
bool Pieces32::takes_floats(std::uint64_t start) const {
    static constexpr int kFar = 200;
    static const std::set<std::string_view> puts = {"fld", "fild", "fbld", "fld1", "fldz", "fldpi", "fldl2e", "fldl2t", "fldlg2", "fldln2"};
    static const std::set<std::string_view> none = {"fwait", "fnop", "fxam", "ffree", "fldcw", "fstcw", "fnstcw", "fstsw", "fnstsw", "fclex", "fnclex"};
    static const std::set<std::string_view> two = {"fxch", "fscale", "fprem", "fprem1", "fyl2x", "fyl2xp1", "fpatan", "fcompp", "fucompp"};   // (they work on two)
    static const std::set<std::string_view> takes = {"fcomp", "fucomp", "ficomp", "fstp", "fistp", "fbstp", "fyl2x", "fyl2xp1", "fpatan"};
    static const std::set<std::string_view> gives = {"fptan", "fsincos", "fxtract"};
    const auto from = at_.find(start);
    if (from == at_.end()) return false;
    int depth = 0;
    std::set<std::size_t> gone;
    for (std::size_t i = from->second, n = 0; i < listing_.lines.size() && n < kFar; ++i, ++n) {
        const Assembly32::Line& line = listing_.lines[i];
        if (line.label) continue;
        const std::string_view m = mnemonic_of(line.text);
        const std::string_view operands = text::trim(std::string_view(line.text).substr(line.text.find(m) + m.size()));
        if (m == "call" || m.starts_with("ret") || m == "db" || m == "dd" || m == "dw" || m == "int3") return false;
        if (m == "jmp") {
            const auto to = operands.find('[') == std::string_view::npos ? label_address(operands.substr(operands.rfind(' ') + 1)) : std::nullopt;
            const auto there = to ? at_.find(*to) : at_.end();
            if (there == at_.end() || !gone.insert(there->second).second) return false;
            i = there->second - 1;
            continue;
        }
        if (!m.starts_with('f') || none.contains(m)) continue;
        if (puts.contains(m)) {
            if (operands.starts_with("st") && depth == 0) return true;   // (`fld st0`)
            ++depth;
            continue;
        }
        if (m.starts_with("fs") && (m == "fsave" || m == "fstenv")) return false;
        if (m == "fnsave" || m == "fnstenv" || m == "frstor" || m == "fldenv" || m == "finit" || m == "fninit") return false;
        const bool arithmetic_pop = m.ends_with('p') && (m.starts_with("fadd") || m.starts_with("fsub") || m.starts_with("fmul") || m.starts_with("fdiv"));
        if (depth < (two.contains(m) || arithmetic_pop ? 2 : 1)) return true;
        if (m == "fcompp" || m == "fucompp") depth -= 2;
        else if (takes.contains(m) || arithmetic_pop) --depth;
        else if (gives.contains(m)) ++depth;
    }
    return false;
}

Pieces32::Uses Pieces32::uses(std::uint64_t start) const {
    Uses out;
    const auto [own_first, own_end] = lines(start);
    if (own_first == own_end) return out;
    const std::vector<Assembly32::Line> body = whole(start);   // (with the pieces of it that stand somewhere else)
    static constexpr std::size_t first = 0;
    const std::size_t end = body.size();
    std::set<std::uint64_t> ranges;   // its own beginning and those of its pieces
    for (const Assembly32::Line& line : body)
        if (line.label && (line.at == start || apart_.contains(line.at))) ranges.insert(line.at);
    for (const std::uint64_t range : ranges) {
        const auto [from, to] = lines(range);
        table_ends(from, to, out);
    }
    // What ECX holds at a call through a pointer: the object, unless it is the pointer's own base, was pushed (an argument on its way) or was used as a
    // number. What it held at the start says something only where the method's table is read through it.
    bool written = false, used = false;
    std::string table;   // the register `mov reg, [ecx]` read last
    bool pushed = false;
    std::set<std::string, std::less<>> saved;   // the registers its first push of saves
    bool ecx = true;   // (a method that goes on to its class's base hands over what it was given)
    bool framed = false;   // `mov ebp, esp` was met: [ebp + n] is one of its arguments, and a function given as an argument is no method
    bool edx = false;   // EDX was given a value that nothing has read since: at a call through a pointer it is an argument (OPENGL32's `mov edx, [edx+18h] / call [ecx+0E90h]`)
    static const Regex sets_edx(R"(^\s*(?:mov\w*|lea|xor|sub)\s+edx,)"), names_edx(R"(\b(?:edx|dx|dl|dh)\b)"), takes_edx(R"(^\s*(?:div|idiv|mul|imul|cdq|cwd|shld|shrd|rep\w*)\b)");
    for (std::size_t i = first; i < end; ++i) {
        const Assembly32::Line& line = body[i];
        if (line.label) continue;
        const std::string_view m = mnemonic_of(line.text);
        if (const std::size_t at = line.text.find(" ecx"); at != std::string::npos && m != "push" && m != "cmp" && m != "test" && line.text.find_first_not_of(' ', line.text.find(m) + m.size()) == at + 1) ecx = true;
        const std::string_view operands = std::string_view(line.text).substr(line.text.find(m) + m.size());
        const std::size_t given = operands.find_first_not_of(' ');
        const std::string_view first_operand = given == std::string_view::npos ? std::string_view() : operands.substr(given);
        const std::size_t comma = first_operand.find(',');
        if (m.starts_with("mov") && first_operand.starts_with("ebp, esp")) framed = true;
        if (const std::size_t open = operands.find('['); (m == "call" || m == "jmp") && operands.find("__imp_") == std::string_view::npos && operands.find('*') == std::string_view::npos &&
                                                         (open != std::string_view::npos || (first_operand.size() == 3 && first_operand[0] == 'e'))) {
            const bool argument = framed && open != std::string_view::npos && operands.substr(open + 1).starts_with("ebp + ");
            const std::string_view base = open == std::string_view::npos ? first_operand : operands.substr(open + 1, 3);
            if (!argument && base != "ecx" && !used && (written || (!table.empty() && base == table))) out.object = true;
            if (!argument && edx && !names_edx.test(operands)) out.object = true;
            out.pointer = true;
        } else if (m == "call" || m == "jmp" || m == "test") {
        } else if (m == "push" || m == "cmp" || m.starts_with("rep") || operands.find(" cl") != std::string_view::npos) {
            if (m.starts_with("rep") || first_operand.starts_with("ecx") || operands.find(", ecx") != std::string_view::npos || operands.find(" cl") != std::string_view::npos) used = true;
        } else if (first_operand.starts_with("ecx,")) {
            if (m.starts_with("mov") || m == "lea") {
                written = true;
                used = false;
                table.clear();
            }
        } else if (comma != std::string_view::npos && first_operand.substr(comma) == ", dword [ecx]")
            table = std::string(first_operand.substr(0, comma));
        else if (comma != std::string_view::npos && first_operand.substr(comma).starts_with(", ecx") && first_operand[0] == '[')
            used = true;
        if (sets_edx.test(line.text)) edx = true;
        else if (m == "call" || takes_edx.test(line.text) || names_edx.test(line.text)) edx = false;
        if (m == "call") {
            written = used = false;
            table.clear();
        }
        if (ecx && (m == "call" || m == "jmp"))
            (void)each_word(line.text, [&](std::string_view w) {
                if (const auto a = label_address(w)) out.given_to.insert(*a);
                if (w.starts_with("__imp_")) out.given.insert(std::string(w));
                return std::string(w);
            });
        if (m == "push") {
            static constexpr std::array<std::string_view, 5> kKept = {"ebx", "esi", "edi", "ebp", "ecx"};
            const std::string_view what = text::trim(operands);
            if (std::ranges::find(kKept, what) == kKept.end() || !saved.emplace(what).second) pushed = true;
        }
        if (m == "call") {
            if (pushed)
                (void)each_word(line.text, [&](std::string_view w) {
                    if (const auto a = label_address(w)) out.pushed_to.insert(*a);
                    if (w.starts_with("__imp_")) out.pushed.insert(std::string(w));
                    return std::string(w);
                });
            pushed = false;
            ecx = false;
            if (const auto called = label_address(text::trim(operands)); called) {
                std::size_t behind = i + 1;
                while (behind < end && body[behind].label) ++behind;
                const std::string_view next_text = behind < end ? text::trim(body[behind].text) : std::string_view();
                std::uint32_t words = 0;
                if (next_text == "pop ecx") words = 1;
                else if (next_text.starts_with("add esp, ")) {
                    const std::string_view number = next_text.substr(9);
                    words = (number.starts_with("0x") ? text::parse_int<std::uint32_t>(number.substr(2), 16) : text::parse_int<std::uint32_t>(number)).value_or(0) / 4;
                }
                if (words != 0) {
                    const auto [known, first_time] = out.cleaned.try_emplace(*called, words);
                    if (!first_time) known->second = std::min(known->second, words);
                }
            }
        }
        const bool branch = (m == "call" || m.starts_with("j") || m.starts_with("loop")) && line.text.find('[') == std::string::npos;
        if (line.text.find("fs:") != std::string::npos && line.text.find("db ") == std::string::npos) out.frame_chain = true;
        (void)each_word(line.text, [&](std::string_view w) {
            if (const auto a = label_address(w); a && !ranges.contains(holder(*a).value_or(0)) && !(m == "cmp" && out.ends.contains(*a))) (branch ? out.branches : out.data).insert(*a);
            if (w.starts_with("__imp_")) out.imports.insert(std::string(w));
            return std::string(w);
        });
    }
    // (KERNEL32's own 64-bit product and difference, which its caller keeps as `mov [ecx], eax / mov [ecx+4], edx`)
    static const Regex puts_edx(R"(^\s*(?:(?:mov\w*|lea|pop|imul)\s+(?:edx|dx|dl|dh)\b|(?:xor|sub|sbb)\s+edx,\s*edx\b|or\s+edx,\s*(?:-1|0xffffffff)|(?:cdq|cwd|rdtsc)\b|i?mul\s[^,]*$))");
    static const Regex behind_comma(R"(,.*\b(?:edx|dx|dl|dh)\b)"), divides(R"(^\s*i?div\b)");
    std::optional<std::uint64_t> called;   // the function called last, while EDX is as it left it
    const std::string* flags_of = nullptr;   // the call whose flags are still there (moving, pushing and popping leave them)
    for (std::size_t k = first; k < end; ++k) {
        const Assembly32::Line& line = body[k];
        if (line.label) continue;
        const std::string_view m = mnemonic_of(line.text);
        const bool on_flags = m.starts_with("set") || m.starts_with("cmov") || m == "adc" || m == "sbb" || m == "lahf" || m == "pushf" || m == "pushfd" || m == "into" ||
                              (m.starts_with('j') && m != "jmp" && m != "jecxz" && m != "jcxz");
        if (flags_of != nullptr && on_flags) {
            out.flags = true;
            (void)each_word(*flags_of, [&](std::string_view w) {
                if (const auto a = label_address(w)) out.gives_flags.insert(*a);
                return std::string(w);
            });
        }
        if (m == "call" || (m == "db" && line.text.find("; call ") != std::string::npos)) flags_of = &line.text;
        else if (m == "dd" && flags_of != nullptr && mnemonic_of(*flags_of) == "db") flags_of = &line.text;   // (`db 2Eh, 0FFh, 14h, 8Dh ; call cs:[ecx*4 + ..] / dd the table`)
        else if (!m.starts_with("mov") && m != "push" && m != "pop" && m != "lea" && m != "xchg" && m != "nop" && m != "not") flags_of = nullptr;
        std::string_view operands = text::trim(std::string_view(line.text).substr(line.text.find(m) + m.size()));
        for (const std::string_view distance : {std::string_view("near "), std::string_view("short ")})
            if (operands.starts_with(distance)) operands.remove_prefix(distance.size());
        if (m == "call") {
            called = label_address(operands);
            continue;
        }
        if (m == "jmp")
            if (const auto to = label_address(operands); to && std::ranges::binary_search(starts_, *to)) out.passes.insert(*to);
        if (called && m.starts_with("ret")) out.passes.insert(*called);
        if (m == "jmp" || m.starts_with("ret") || m == "db" || m == "dd" || m == "dw" || m == "int3") called.reset();
        if (!called) continue;
        const bool put = puts_edx.test(line.text);
        const bool own = line.text.find("edx, edx") != std::string::npos && m != "mov";   // (`xor edx, edx` reads nothing)
        if (put ? !own && behind_comma.test(line.text) : names_edx.test(line.text) || divides.test(line.text)) out.wide.insert(*called);
        if (put || out.wide.contains(*called)) called.reset();
    }
    values_read(body, out);
    registers_kept(body, out);
    registers_taken(body, out);
    out.callers_frame = reads_callers_frame(body);
    out.segments = through_segments(body);
    // (OLECLI32's `mov eax, [the 16-bit function's address] / jmp` into the common part of its thunks: a function takes nothing in EAX otherwise)
    // (nor a number in ECX or EDX: USER32's `mov cl, 47h / jmp` into the common part of its calls. DestroyIcon's C had no number, and Explorer crashed)
    static const Regex number(R"(^(?:e?cx|c[lh]|e?dx|d[lh]),\s*(?:strict\s+)?(?:byte\s+|word\s+|dword\s+)?(?:0x[0-9a-fA-F]+|[0-9]+)$)");
    const auto register_of = [](std::string_view operands) { return operands.substr(0, operands.find(',')).find('d') == std::string_view::npos ? 'c' : 'd'; };
    bool eax = false;
    char counted = 0;
    for (std::size_t k = first; k < end; ++k) {
        const Assembly32::Line& line = body[k];
        if (line.label) continue;   // (every instruction has one)
        const std::string_view m = mnemonic_of(line.text);
        std::string_view operands = text::trim(std::string_view(line.text).substr(line.text.find(m) + m.size()));
        for (const std::string_view distance : {std::string_view("near "), std::string_view("short ")})
            if (operands.starts_with(distance)) operands.remove_prefix(distance.size());
        if (m == "jmp" && (eax || counted != 0))
            if (const auto to = label_address(operands); to && std::ranges::binary_search(starts_, *to) && !ranges.contains(*to)) {
                if (eax) out.hands_eax.insert(*to);
                else out.hands_number.insert_or_assign(*to, counted);
            }
        eax = m == "mov" && operands.starts_with("eax,");
        counted = m.starts_with("mov") && number.test(operands) ? register_of(operands) : 0;
        // (KERNEL32's handler of a fault goes back by a row of returns, one for each number of arguments: `ret / ret 4 / ret 8 ..`. As C the row was its
        // first, and a program that gave lstrlenA a bad pointer crashed, RAPLAYER)
        const std::size_t comment = m == "db" ? line.text.find("; lea ") : std::string::npos;
        const std::string_view lea = m == "lea" ? operands : comment != std::string::npos ? std::string_view(line.text).substr(comment + 6) : std::string_view();
        const std::size_t open = lea.find('[');
        if (open == std::string_view::npos || lea.find('*') != std::string_view::npos || open + 1 >= lea.size() || lea[open + 1] != 'e') continue;
        const std::string_view names = m == "lea" ? std::string_view(line.text) : k + 1 < end ? std::string_view(body[k + 1].text) : std::string_view();
        (void)each_word(names, [&](std::string_view w) {
            if (const auto to = label_address(w); to && code(*to) && std::ranges::binary_search(starts_, *to)) out.entered.insert(*to);
            return std::string(w);
        });
    }
    for (const std::uint64_t range : ranges) {   // (it, or a piece of it, that runs on into the next function)
        const auto [from, to] = lines(range);
        const auto behind = std::ranges::upper_bound(starts_, range);
        if (from == to || behind == starts_.end() || to >= listing_.lines.size() || listing_.lines[to].at != *behind || ranges.contains(*behind)) continue;
        std::size_t last = to;
        while (last > from && listing_.lines[last - 1].label) --last;
        if (last == from) continue;
        const std::string& text = listing_.lines[last - 1].text;
        const std::string_view m = mnemonic_of(text);
        if (range == start) {
            const std::size_t comment = m == "db" ? text.find("; ") : std::string::npos;   // (an instruction written as bytes, which its comment has)
            const std::string_view does = m != "db" ? m : comment != std::string::npos ? mnemonic_of(std::string_view(text).substr(comment + 2)) : std::string_view();
            static const std::set<std::string_view> ends = {"", "jmp", "call", "int3", "int", "hlt", "ud2", "nop", "db", "dw", "dd"};   // (behind a call: one that does not come back)
            if (!ends.contains(does) && !does.starts_with("ret") && !does.starts_with("iret")) out.runs_on = *behind;
        }
        const std::string_view operands = text::trim(std::string_view(text).substr(text.find(m) + m.size()));
        if (m == "mov" && operands.starts_with("eax,")) out.hands_eax.insert(*behind);
        if (m.starts_with("mov") && number.test(operands)) out.hands_number.insert_or_assign(*behind, register_of(operands));
    }
    // (`jmp [slot]` and nothing else: an import's stub)
    std::size_t i = first;
    while (i < end && body[i].label) ++i;
    out.stub = i < end && body[i].text.find("jmp dword [__imp_") != std::string::npos;
    if (out.stub) {   // (that import alone: stubs nothing names follow it, and are no functions of their own -- MSPAINT's of CWnd::Default)
        out.imports.clear();
        (void)each_word(body[i].text, [&](std::string_view w) {
            if (w.starts_with("__imp_")) out.imports.insert(std::string(w));
            return std::string(w);
        });
    }
    return out;
}

// C has no word for a segment register: what goes through one comes out as a plain pointer, and nothing in the C says so. So the instructions are asked, as the
// writer gives them (`mov eax, [gs:ecx]`), or Capstone's text behind bytes (`db 0x65,0x8B,0x01 ; mov eax, dword ptr gs:[ecx]`).
bool Pieces32::through_segments(const std::vector<Assembly32::Line>& body) {
    // (KERNEL32's sub_001ADC reads the 16-bit side's number through GS, and the check, whose memory is flat, finds its C right)
    static const Regex loads(R"(\bmov (?:[defgs]s), ?|\bl[defgs]s e?[a-ds][xpi],)");
    // (a flat program's compiler writes neither: KERNEL32's sub_0395C4 has `ss:[esi]` because its callers come with another DS, and its GS and ES readers are
    // handed a selector. CS is left out: a table in the code is the same memory either way. A string instruction's ES:EDI is no choice of its author's)
    static const Regex memory(R"(\[(?:gs|ss):|\b(?:gs|ss):\[|\[es:)"), by_es(R"(\bes:\[)"), string_work(R"(\b(?:movs|stos|scas|cmps|ins)[bwd]\b)");
    static const Regex pops(R"(^\s*pop ([defgs]s)\b)"), pushes(R"(^\s*push )"), pushes_segment(R"(^\s*push [cdefgs]s\b)");
    bool saved = false, other = false;   // a segment register was pushed; the instruction before pushed something else
    for (const Assembly32::Line& line : body) {
        if (line.label) continue;
        if (loads.test(line.text) || memory.test(line.text) || (by_es.test(line.text) && !string_work.test(line.text))) return true;
        // (`push es / .. / pop es` and `push ds / pop es` leave every one flat: COMCTL32's sub_00CCD2. `push eax / pop es` is a load)
        if (pops.test(line.text) && (other || !saved)) return true;
        const bool segment = pushes_segment.test(line.text);
        saved |= segment;
        other = !segment && pushes.test(line.text);
    }
    return false;
}

bool Pieces32::reads_callers_frame(const std::vector<Assembly32::Line>& body) {
    for (const Assembly32::Line& line : body) {
        if (line.label) continue;
        std::string_view text = line.text;
        if (mnemonic_of(text) == "db") {   // (an instruction written as bytes, which its comment has)
            const std::size_t comment = text.find("; ");
            if (comment == std::string_view::npos) continue;
            text.remove_prefix(comment + 2);
        }
        const std::string_view m = mnemonic_of(text);
        if (m == "call") return false;   // (__EH_prolog makes the frame)
        const std::string_view operands = text::trim(text.substr(text.find(m) + m.size()));
        if (operands.find("[ebp") != std::string_view::npos || operands.find("+ ebp") != std::string_view::npos) return true;
        if (m == "enter" || (m != "push" && m != "cmp" && m != "test" && operands.starts_with("ebp"))) return false;
    }
    return false;
}

void Pieces32::registers_taken(const std::vector<Assembly32::Line>& body, Uses& out) {
    const auto named = [](std::string_view text) {   // the registers a text names, as bits
        unsigned bits = 0;
        (void)each_word(text, [&](std::string_view w) {
            if (w == "ecx" || w == "cx" || w == "cl" || w == "ch") bits |= 1;
            if (w == "edx" || w == "dx" || w == "dl" || w == "dh") bits |= 2;
            return std::string(w);
        });
        return bits;
    };
    std::map<std::uint64_t, std::size_t> labels;
    for (std::size_t i = 0; i < body.size(); ++i)
        if (body[i].label) labels.try_emplace(body[i].at, i);
    std::set<std::pair<std::size_t, unsigned>> seen;
    std::vector<std::pair<std::size_t, unsigned>> ways = {{0, 0}};   // (where a way goes on, the registers it has given a value)
    while (!ways.empty()) {
        auto [i, written] = ways.back();
        ways.pop_back();
        for (; i < body.size() && written != 3 && seen.emplace(i, written).second; ++i) {
            if (body[i].label) continue;
            std::string_view text = body[i].text;
            if (mnemonic_of(text) == "db") {   // (an instruction written as bytes, which its comment has)
                const std::size_t comment = text.find("; ");
                if (comment == std::string_view::npos) break;
                text.remove_prefix(comment + 2);
            }
            std::string_view m = mnemonic_of(text), operands = text::trim(text.substr(text.find(m) + m.size()));
            unsigned reads = 0, writes = 0;
            if (m.starts_with("rep") || m == "lock") {
                if (m != "lock") reads = writes = 1;
                m = mnemonic_of(operands);
                operands = text::trim(operands.substr(operands.find(m) + m.size()));
            }
            if (m.ends_with("_")) m.remove_suffix(1);
            if (m == "dd" || m == "dw" || m == "int3" || m.starts_with("ret")) break;
            const std::size_t comma = operands.find(',');
            const std::string_view first = text::trim(operands.substr(0, comma)), second = comma == std::string_view::npos ? std::string_view() : text::trim(operands.substr(comma + 1));
            const bool memory = first.find('[') != std::string_view::npos;
            if (m == "call" || m == "jmp" || m.starts_with('j') || m.starts_with("loop")) {
                if (m.starts_with("loop") || m == "jecxz" || m == "jcxz") reads |= 1;
                if (memory || (m == "call" || m == "jmp")) reads |= named(operands);
                out.takes |= reads & ~written;
                std::string_view target = operands;
                for (const std::string_view distance : {std::string_view("near "), std::string_view("short ")})
                    if (target.starts_with(distance)) target.remove_prefix(distance.size());
                if (const auto to = label_address(target)) {
                    const auto own = labels.find(*to);
                    if (own != labels.end() && m != "call") ways.emplace_back(own->second, written);
                    else out.leaves_to[*to] |= ~written & 3U;
                }
                if (m == "call" || m == "jmp") break;   // (behind a call both are what it left)
                continue;
            }
            const bool nothing = first == second || (m == "lea" && second.starts_with("[" + std::string(first)) && (second.size() == 5 || second.ends_with("+ 0]")));   // (`mov edx, edx` fills space)
            if (m == "push" && !memory) continue;   // (kept, or room for a variable)
            if ((m == "mov" || m == "lea") && nothing) continue;
            if ((first == second && (m == "xor" || m == "sub" || m == "sbb")) || (m == "and" && second.ends_with(" 0") && !memory) || (m == "or" && !memory && (second.ends_with("-1") || second.ends_with("0xffffffff")))) writes |= named(first);
            else if (!memory && (m.starts_with("mov") || m == "lea" || m == "pop" || m.starts_with("set") || (m == "imul" && second.find(',') != std::string_view::npos))) {
                reads |= named(second);
                writes |= named(first);
            } else {
                reads |= named(operands);
                if (!memory && m != "cmp" && m != "test") writes |= named(first);
            }
            if (m == "div" || m == "idiv") reads |= 2;
            if (m == "cdq" || m == "cwd" || m == "rdtsc" || ((m == "mul" || m == "imul") && comma == std::string_view::npos)) writes |= 2;
            if (m == "cpuid") writes |= 3;
            out.takes |= reads & ~written;
            written |= reads | writes;
        }
    }
}

void Pieces32::registers_kept(const std::vector<Assembly32::Line>& body, Uses& out) {
    const auto bit = [](std::string_view name) -> unsigned {
        static constexpr std::array<std::pair<std::string_view, unsigned>, 8> kNames = {{{"ebx", 1}, {"bx", 1}, {"bl", 1}, {"bh", 1}, {"esi", 2}, {"si", 2}, {"edi", 4}, {"di", 4}}};
        const auto it = std::ranges::find(kNames, name, &std::pair<std::string_view, unsigned>::first);
        return it == kNames.end() ? 0U : it->second;
    };
    for (const Assembly32::Line& line : body) {
        if (line.label) continue;
        std::string_view text = line.text;
        if (mnemonic_of(text) == "db") {   // (an instruction written as bytes, which its comment has)
            const std::size_t comment = text.find("; ");
            if (comment == std::string_view::npos) continue;
            text.remove_prefix(comment + 2);
        }
        std::string_view m = mnemonic_of(text), operands = text::trim(text.substr(text.find(m) + m.size()));
        if (m.starts_with("rep") || m == "lock") {
            m = mnemonic_of(operands);
            operands = text::trim(operands.substr(operands.find(m) + m.size()));
        }
        const std::size_t comma = operands.find(',');
        const std::string_view first = text::trim(operands.substr(0, comma)), second = comma == std::string_view::npos ? std::string_view() : text::trim(operands.substr(comma + 1));
        if (m.starts_with("pusha")) out.keeps |= 7;
        else if (m == "push") out.keeps |= first.size() == 3 ? bit(first) : 0;
        else if (m.starts_with("mov") && first.find('[') != std::string_view::npos && (first.find("esp") != std::string_view::npos || first.find("ebp") != std::string_view::npos))
            out.keeps |= second.size() == 3 ? bit(second) : 0;
        if (m.starts_with("movs") && !m.starts_with("movsx")) out.puts |= 6;
        else if (m.starts_with("cmps")) out.puts |= 6;
        else if (m.starts_with("lods")) out.puts |= 2;
        else if (m.starts_with("stos") || m.starts_with("scas")) out.puts |= 4;
        else if (m == "cpuid") out.puts |= 1;
        else if (m == "xchg") out.puts |= bit(first) | bit(second);
        else if (m != "push" && m != "cmp" && m != "test" && m != "call" && m != "jmp" && m != "bt" && m != "mul" && m != "div" && m != "idiv" && !(m == "imul" && comma == std::string_view::npos) &&
                 first != second && !(m == "lea" && second.starts_with("[" + std::string(first)) && (second.size() == 5 || second.ends_with("+ 0]"))))
            out.puts |= bit(first);   // (`mov edi, edi` and `lea esi, [esi]` only fill space)
        else if (first == second && (m == "xor" || m == "sub" || m == "sub_" || m == "xor_" || m == "sbb" || m == "sbb_")) out.puts |= bit(first);
    }
}

// Whether an instruction reads or writes an element of a table by its number, `[edi*4 + table]`: written so, or as bytes with the instruction in the comment.
static bool reads_by_number(std::string_view line) {
    if (const std::size_t comment = line.find("; "); mnemonic_of(line) == "db" && comment != std::string_view::npos) line.remove_prefix(comment + 2);
    const std::string_view m = mnemonic_of(line);
    const std::size_t open = line.find('['), close = line.find(']');
    return m != "jmp" && m != "call" && open != std::string_view::npos && close != std::string_view::npos && line.substr(open, close - open).find('*') != std::string_view::npos;
}

// ... or by a number a register holds already multiplied, `[eax + table]` (GLU32's rows of 900h bytes, the first of them number 1).
static bool reads_by_register(std::string_view line) {
    static const Regex held(R"(\[[^\]]*\be(?:[abcd]x|[sd]i|bp)\b[^\]]*\])");
    if (const std::size_t comment = line.find("; "); mnemonic_of(line) == "db" && comment != std::string_view::npos) line.remove_prefix(comment + 2);
    const std::string_view m = mnemonic_of(line);
    return m != "jmp" && m != "call" && held.test(line);
}

// Whether no table can begin at an instruction, or inside it: the one in front goes on into it, and no table of the code itself begins just behind (one whose
// numbers begin at 1 is named by the place an element before it: ICCVID's squares, ACCESS.CPL's times).
bool Pieces32::no_table_at(std::uint64_t address) const {
    static constexpr std::uint64_t kBehind = 256;   // (thirty-two elements of eight bytes: OLEAUT32's powers of ten are counted from 27 before the first)
    const auto it = at_.find(address);
    if (it == at_.end()) return false;
    for (std::size_t i = it->second; i < listing_.lines.size() && listing_.lines[i].at <= address + kBehind; ++i) {
        const std::string_view text = text::trim(listing_.lines[i].text);
        if (listing_.lines[i].label || !text.starts_with("db ") || text.find(';') != std::string_view::npos || call_in_bytes(listing_.lines[i])) continue;
        // (what only fills up to the next function is no table)
        const std::vector<std::string_view> bytes = text::split(text.substr(3), ',');
        if (std::ranges::any_of(bytes, [&](std::string_view b) { return text::trim(b) != text::trim(bytes[0]); })) return false;
    }
    for (std::size_t i = it->second; i > 0; --i) {
        std::string_view line = listing_.lines[i - 1].text;
        if (listing_.lines[i - 1].label || line.find(" equ $") != std::string_view::npos) continue;
        if (const std::size_t comment = line.find("; "); mnemonic_of(line) == "db" && comment != std::string_view::npos) line.remove_prefix(comment + 2);
        const std::string_view m = mnemonic_of(line);
        const bool data = m == "db" || m == "dw" || m == "dd" || m == "dq" || m == "times" || m == "align";
        return !data && !m.empty() && m != "jmp" && !m.starts_with("ret") && !m.starts_with("iret") && m != "int3" && m != "nop" && m != "hlt";
    }
    return false;
}

Pieces32::Object Pieces32::write(const std::map<std::uint64_t, std::string>& wanted, const std::set<std::uint64_t>& middles,
                                 const std::function<std::optional<std::string>(std::uint64_t)>& function,
                                 const std::function<std::optional<std::string>(std::uint64_t)>& data, const std::optional<Section>& kept,
                                 const std::function<std::optional<std::string>(std::uint64_t, bool)>& before_data) const {
    Object out;
    std::map<std::uint64_t, std::string> as, pieces;
    std::set<std::string> externs, slots;
    std::set<std::uint64_t> labels;
    for (bool again = true; again;) {   // (again without the ones that could not be written, which others may have gone on into)
        again = false;
        as.clear();
        pieces.clear();
        externs.clear();
        slots.clear();
        labels = middles;
        std::vector<std::uint64_t> pending;
        for (const auto& [start, symbol] : wanted) {
            // (a place inside a function that no list has as one of its own, FM20's behind a table: written by itself it would stand there twice)
            const bool begins = std::ranges::binary_search(starts_, start);
            const std::uint64_t whose = begins ? start : holder(start).value_or(start);
            if (whose != start) labels.insert(start);
            if (!out.refused.contains(whose) && as.try_emplace(whose, begins ? symbol : std::string()).second) pending.push_back(whose);
        }
        while (!pending.empty()) {
            const std::uint64_t start = pending.back();
            pending.pop_back();
            const auto [first, end] = lines(start);
            const auto next = std::ranges::upper_bound(starts_, start);
            std::string why, body;
            Uses found;
            table_ends(first, end, found);
            if (first == end) why = "no instruction of the listing begins there";
            std::size_t instruction = 0;   // where in `body` the last label's instruction begins
            for (std::size_t i = first; i < end && why.empty(); ++i) {
                const Assembly32::Line& line = listing_.lines[i];
                if (line.label) {
                    body += std::format("@{:x}\n", line.at);   // (written if something names it: known at the end)
                    instruction = body.size();
                    continue;
                }
                const std::string_view m = mnemonic_of(line.text);
                const bool through = line.text.find('[') != std::string::npos;   // (`call dword [table]` reads data: it goes to no place it names)
                const bool jump = !through && m.starts_with("j"), near_jump = jump && m != "jecxz" && m != "jcxz";
                const bool branch = jump || (m == "call" && !through) || m.starts_with("loop") || line.text.find("-($+") != std::string::npos;
                if (line.text.find(" equ $") != std::string::npos) {   // (a label for the inside of the instruction before it)
                    body += line.text + "\n";
                    continue;
                }
                bool outside = false, no_code = false;
                const bool indexed = reads_by_number(line.text) || (m == "dd" && i > first && reads_by_number(listing_.lines[i - 1].text));
                const bool based = indexed || reads_by_register(line.text) || (m == "dd" && i > first && reads_by_register(listing_.lines[i - 1].text));
                std::string said = each_word(line.text, [&](std::string_view w) -> std::string {
                    const std::string same(w);
                    if (w.starts_with("__imp_")) slots.insert(same);
                    if (w == "IMAGE") why = "it names a place the listing has no label for";
                    const auto a = label_address(w);
                    if (!a) return same;
                    if (*a >= start && (next == starts_.end() || *a < *next) && at_.contains(*a)) {
                        labels.insert(*a);
                        return same;
                    }
                    if (const auto table = found.ends.find(*a); m == "cmp" && table != found.ends.end()) {
                        if (table->second >= start && (next == starts_.end() || table->second < *next)) {   // (its own, behind its instructions)
                            labels.insert(table->second);
                            return std::format("(D{:x}+0x{:x})", table->second, *a - table->second);
                        }
                        if (const auto place = data(table->second)) {
                            externs.insert(place->substr(0, place->find_first_of("+-")));
                            return std::format("({}+0x{:x})", *place, *a - table->second);
                        }
                    }
                    if (const bool no_table = based && before_data && code(*a) && no_table_at(*a); no_table || (indexed && before_data && code(*a)))
                        if (const auto place = before_data(*a, no_table)) {
                            externs.insert(place->substr(0, place->find_first_of("+-")));
                            return "(" + *place + ")";
                        }
                    const bool begins = std::ranges::binary_search(starts_, *a);
                    if (begins && !as.contains(*a) && (near_jump || m == "call" || !(jump || m.starts_with("loop")))) {
                        if (const auto symbol = function(*a)) {
                            outside = true;
                            externs.insert(*symbol);
                            return *symbol;
                        }
                    }
                    if (!begins && (!code(*a) || (!branch && !holder(*a)))) {   // (in front of the first function: a table, though it reads as code)
                        if (const auto place = data(*a)) {
                            // (KERNEL32 keeps its calls of drivers among its data, `int 20h` and a number, which the driver's side writes over)
                            const auto there = m == "call" ? bytes_(*a, 2) : std::nullopt;
                            const bool service = there && (*there)[0] == 0xCD && (*there)[1] == 0x20;
                            if (branch && !service) {   // (a jump to a text: a text itself, read as instructions)
                                no_code = true;
                                return same;
                            }
                            externs.insert(place->substr(0, place->find_first_of("+-")));
                            return "(" + *place + ")";
                        }
                    }
                    const auto in = holder(*a);   // (a place inside another function: that one too, from here)
                    if (branch && !at_.contains(*a) && begins) {
                        why = std::format("it goes to {:x}, a function the listing has no instruction of", *a);
                        return same;
                    }
                    if (branch && (!in || !at_.contains(*a))) {
                        no_code = true;
                        return same;
                    }
                    if (!in || !at_.contains(*a) || out.refused.contains(*in)) {
                        why = std::format("nothing of the build is at {:x}, which it names", *a);
                        return same;
                    }
                    if (as.try_emplace(*in, std::string()).second) pending.push_back(*in);
                    labels.insert(*a);
                    outside = true;
                    return same;
                });
                // (a jump out of the module: a table read as instructions, its bytes)
                if (branch && !no_code && (line.text.find(" 0x") != std::string::npos || line.text.find("dd 0x") != std::string::npos)) no_code = true;
                if (no_code) {
                    std::size_t last = i;
                    while (last + 1 < end && !listing_.lines[last + 1].label) ++last;
                    const std::uint64_t stop = last + 1 < listing_.lines.size() && listing_.lines[last + 1].label ? listing_.lines[last + 1].at : line.at;
                    const std::optional<ByteView> raw = stop > line.at && stop - line.at < 16 ? bytes_(line.at, stop - line.at) : std::nullopt;
                    if (!raw) {
                        why = std::format("the bytes at {:x} are neither code nor data", line.at);
                        continue;
                    }
                    body.resize(instruction);
                    std::string listed;
                    for (const std::uint8_t x : *raw) listed += std::format("{}0x{:02x}", listed.empty() ? "" : ",", x);
                    body += "    db " + listed + "\n";
                    i = last;
                    continue;
                }
                if (outside && near_jump)
                    if (const std::size_t s = said.find(" short "); s != std::string::npos) said.replace(s, 7, " near ");
                body += said + "\n";
            }
            if (!why.empty()) {
                out.refused[start] = why;
                again = true;
                break;
            }
            pieces[start] = std::move(body);
            // (one whose last instruction goes on into the next function: that one follows it here too)
            std::string_view last;
            for (std::size_t i = end; i > first && last.empty(); --i)
                if (const std::string_view m = mnemonic_of(listing_.lines[i - 1].text); !listing_.lines[i - 1].label && m != "nop" && m != "int3" && m != "align") last = m;
            const bool ends = last.starts_with("jmp") || last.starts_with("ret") || last.starts_with("iret") || last.starts_with("d") && last.size() == 2 || last == "times" || last.empty();
            if (!ends && next != starts_.end() && at_.contains(*next) && section(*next) == listing_.lines[first].section && !out.refused.contains(*next) &&
                as.try_emplace(*next, std::string()).second)
                pending.push_back(*next);
        }
    }
    std::string plain, apart;
    std::set<std::string> publics;
    for (const auto& [start, body] : pieces) {
        std::string& code = kept && start >= kept->from && start < kept->to ? apart : plain;
        const std::string symbol = as.at(start).empty() ? function(start).value_or(std::string()) : as.at(start);
        code += "\n";
        if (!symbol.empty() && publics.insert(symbol).second) {
            code += std::format("global {}\n{}:\n", symbol, symbol);
            out.symbols[start] = symbol;
        }
        for (const std::string_view l : text::split(body, '\n')) {
            if (l.empty()) continue;
            if (l[0] != '@') {
                code += std::string(l) + "\n";
                continue;
            }
            const std::uint64_t a = text::parse_int<std::uint64_t>(l.substr(1), 16).value_or(0);
            if (middles.contains(a)) code += std::format("global _codebreaker_at_{:x}\n_codebreaker_at_{:x}:\n", a, a);
            if (a == start || labels.contains(a)) code += listing_.lines[at_.at(a)].text + "\n";
        }
    }
    std::string& t = out.source;
    t = "; the functions C does not say, as the module's own instructions\nbits 32\n";
    for (const std::string& p : listing_.prelude) t += p + "\n";
    for (const std::string& e : externs)
        if (!publics.contains(e)) t += "extern " + e + "\n";
    // (`call [slot]` reads the linker's own slot, which it calls __imp_ and the import's symbol: a slot holds a variable's address as well as a function's,
    // MSVCRT20's _commode in CDPLAYER's start)
    std::map<std::string, std::string, std::less<>> own;
    std::size_t n = 0;
    for (const std::string& s : slots) {
        const auto import = listing_.imports.find(s);
        if (import == listing_.imports.end()) continue;
        const std::string symbol = std::format("_codebreaker_import_{}", n++);
        own[s] = "__imp_" + symbol;
        t += "extern " + own[s] + "\n";
        const std::string& name = import->second.second;
        out.link.push_back(name.starts_with("#") ? std::format("import '{}' '{}'.{}", symbol, import->second.first, name.substr(1))
                                                 : std::format("import '{}' '{}'.'{}'", symbol, import->second.first, name));
    }
    t += "\nsegment _TEXT use32 class=CODE align=16\n";
    if (!apart.empty()) plain += std::format("group {0} {0}_TEXT\nsegment {0}_TEXT use32 class=CODE align=16\n", kept->name) + apart;
    for (const std::string_view line : text::split(plain, '\n')) {
        t += each_word(line, [&](std::string_view w) {
            const auto slot = own.find(w);
            return slot == own.end() ? std::string(w) : slot->second;
        });
        t += '\n';
    }
    return out;
}

bool takes_register(std::string_view header, std::string_view name, std::string_view in) {
    const std::string pragma = std::format("#pragma aux {} ", name);
    const std::size_t at = header.find(pragma);
    if (at == std::string_view::npos) return false;
    const std::string_view line = header.substr(at, header.find('\n', at) - at);
    const std::size_t parm = line.find(" parm");
    return parm != std::string_view::npos && line.substr(parm, line.find(" value", parm) - parm).find(in) != std::string_view::npos;
}

bool gives_fewer_than(std::string_view text, std::string_view name, std::uint32_t words) {
    const auto part_of_name = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; };
    const std::size_t body = text.find("\n{");
    for (std::size_t at = text.find(name, body == std::string_view::npos ? 0 : body); at != std::string_view::npos; at = text.find(name, at + 1)) {
        std::size_t k = at + name.size();
        if ((at != 0 && part_of_name(text[at - 1])) || k >= text.size() || text[k] != '(') continue;
        std::uint32_t commas = 0;
        int depth = 1;
        bool any = false;
        char quote = 0;
        for (++k; k < text.size() && depth != 0; ++k) {
            const char c = text[k];
            if (quote != 0) {
                if (c == '\\') ++k;
                else if (c == quote) quote = 0;
                continue;
            }
            if (c == '"' || c == '\'') quote = c;
            if (c == ')') --depth;
            else if (c == '(') ++depth;
            else if (c == ',' && depth == 1) ++commas;
            if (depth != 0 && !std::isspace(static_cast<unsigned char>(c))) any = true;
        }
        if ((any ? commas + 1 : 0) < words) return true;
    }
    return false;
}

std::size_t carry_attached(const stdfs::path& built, const formats::pe::Image& original) {
    const auto stored = [](const formats::pe::Image& image) {
        std::size_t end = 0;
        for (const formats::pe::Section& s : image.sections())
            if (s.raw_size != 0) end = std::max<std::size_t>(end, std::size_t{s.raw_ptr} + s.raw_size);
        return end;
    };
    const std::size_t was = stored(original), length = original.data().size();
    if (was == 0 || was >= length || !original.certificates().empty()) return 0;
    for (const formats::pe::DebugEntry& e : original.debug_entries())
        if (e.offset >= was) return 0;
    const formats::pe::Image image = formats::pe::Image::open(built);
    const std::size_t now = stored(image);
    Bytes out(image.data().begin(), image.data().begin() + static_cast<std::ptrdiff_t>(std::min(now, image.data().size())));
    out.resize(now);
    const ByteView attached = original.data().subspan(was);
    out.insert(out.end(), attached.begin(), attached.end());
    for (const formats::pe::ResourceType& type : image.resource_tree())
        for (const formats::pe::ResourceItem& item : type.items) {
            if (!item.file_offset || *item.file_offset + item.size > now) continue;
            for (std::size_t at = static_cast<std::size_t>(*item.file_offset); at + 4 <= *item.file_offset + item.size; at += 4) {
                const std::uint32_t value = out[at] | (out[at + 1] << 8) | (out[at + 2] << 16) | (static_cast<std::uint32_t>(out[at + 3]) << 24);
                const std::size_t moved = value == was ? now : value == length ? out.size() : value;
                for (int k = 0; k < 4; ++k) out[at + k] = static_cast<std::uint8_t>(moved >> (8 * k));
            }
        }
    fs::write_file(built, out);
    return attached.size();
}

std::optional<std::uint64_t> another_place(const Room& original, std::uint64_t built_size, const std::vector<Room>& others, std::size_t turn) {
    constexpr std::uint64_t kStep = 0x10000, kSystem = 0x80000000, kFirst = 0x20000000, kEach = 0x200000, kEnd = 0x70000000;
    const auto meets = [](const Room& a, const Room& b) { return a.base < b.base + b.size && b.base < a.base + a.size; };
    const Room grown{original.base, built_size};
    if (std::ranges::none_of(others, [&](const Room& o) { return meets(grown, o) && !meets(original, o); })) return std::nullopt;
    const auto free = [&](const Room& r) { return std::ranges::none_of(others, [&](const Room& o) { return meets(r, o); }); };
    if (original.base >= kSystem) {   // (memory all programs share: below, each library its own place there, with room to grow, as if all of them moved: ADVAPI32
                                      //  and COMCTL32, each built beside the other's original, were given one place)
        const auto reserve = [](const Room& r) { return (r.size + r.size / 4 + kStep - 1) / kStep * kStep; };
        std::vector<Room> shared{original}, kept;
        for (const Room& o : others)
            if (o.base >= kSystem) shared.push_back(o);
        std::ranges::sort(shared, [](const Room& a, const Room& b) { return a.base != b.base ? a.base > b.base : a.size > b.size; });
        for (const Room& of : shared) {
            const bool mine = of.base == original.base && of.size == original.size;
            Room place{of.base - kStep, mine ? std::max(reserve(of), built_size) : reserve(of)};
            while (place.base >= kSystem && !(free(place) && !meets(place, original) && std::ranges::none_of(kept, [&](const Room& k) { return meets(place, k); }))) place.base -= kStep;
            if (mine) return place.base >= kSystem ? std::optional(place.base) : std::nullopt;
            kept.push_back(place);
        }
        return std::nullopt;
    }
    const std::uint64_t base = kFirst + kEach * turn;   // (each number its own place, so that two that move never meet)
    if (built_size > kEach || base + kEach > kEnd || !free({base, built_size})) return std::nullopt;
    return base;
}

bool is_linked_fixed(std::uint16_t characteristics) {
    constexpr std::uint16_t kRelocationsStripped = 0x0001;
    return (characteristics & kRelocationsStripped) != 0;
}

std::optional<std::uint64_t> another_place(const stdfs::path& original, const formats::pe::Image& pe, std::uint64_t built_size) {
    const std::uint64_t had = pe.optional_header().image_size, base = pe.optional_header().image_base;
    constexpr std::uint64_t kStep = 0x10000;
    if (!pe.header().is_dll() || (built_size + kStep - 1) / kStep <= (had + kStep - 1) / kStep) return std::nullopt;
    std::vector<stdfs::path> files;
    for (const stdfs::directory_entry& e : stdfs::directory_iterator(original.parent_path()))
        if (e.is_regular_file()) files.push_back(e.path());
    std::ranges::sort(files, {}, [](const stdfs::path& p) { return text::lower(fs::to_text(p.filename())); });
    std::vector<Room> others;
    std::size_t turn = 0;
    for (std::size_t i = 0; i < files.size(); ++i) {
        if (text::lower(fs::to_text(files[i].filename())) == text::lower(fs::to_text(original.filename()))) {
            turn = i;
            continue;
        }
        try {
            const formats::pe::Image other = formats::pe::Image::open(files[i]);
            if (other.header().is_dll()) others.push_back({other.optional_header().image_base, other.optional_header().image_size});
        } catch (const Error&) {   // (not a Windows 32-bit file)
        }
    }
    return another_place(Room{base, had}, built_size, others, turn);
}

void move_exports(const stdfs::path& built, const std::map<std::uint32_t, std::uint32_t>& further) {
    if (further.empty()) return;
    const formats::pe::Image image = formats::pe::Image::open(built);
    Bytes out(image.data().begin(), image.data().end());
    const auto word = [&](std::size_t at) {
        return static_cast<std::uint32_t>(out.at(at)) | (static_cast<std::uint32_t>(out.at(at + 1)) << 8) | (static_cast<std::uint32_t>(out.at(at + 2)) << 16) |
               (static_cast<std::uint32_t>(out.at(at + 3)) << 24);
    };
    const auto directory = image.file_offset(image.directory(0).rva);
    if (image.directory(0).rva == 0 || !directory) return;
    const std::uint32_t first = word(static_cast<std::size_t>(*directory) + 16), count = word(static_cast<std::size_t>(*directory) + 20);
    const auto table = image.file_offset(word(static_cast<std::size_t>(*directory) + 28));
    if (!table) return;
    for (const auto& [ordinal, bytes] : further) {
        if (ordinal < first || ordinal - first >= count) continue;
        const std::size_t at = static_cast<std::size_t>(*table) + 4 * std::size_t{ordinal - first};
        const std::uint32_t moved = word(at) + bytes;
        for (int k = 0; k < 4; ++k) out.at(at + static_cast<std::size_t>(k)) = static_cast<std::uint8_t>(moved >> (8 * k));
    }
    fs::write_file(built, out);
}

std::string assemble32(const stdfs::path& folder, const std::string& stem, const std::string& source) {
    fs::write_text(folder / (stem + ".asm"), source);
    x86asm::Request request;
    request.cwd = stdfs::absolute(folder).generic_string();
    request.args = {"-f", "obj", "-w-all", "-o", stem + ".obj", stem + ".asm"};
    request.files[request.cwd + "/" + stem + ".asm"] = Bytes(source.begin(), source.end());
    const x86asm::Result r = x86asm::assemble(request);
    for (const auto& [file, bytes] : r.files) fs::write_file(folder / fs::from_text(file), bytes);
    return r.exit == 0 ? std::string() : trimmed_tail(r.messages.empty() ? "the assembler failed" : r.messages, 600);
}

}  // namespace cb::build::module::internal
