// own_assembler.cpp -- see own_assembler.hpp.
#include "toolchain/asm/own_assembler.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <format>
#include <set>
#include <utility>

#include "core/text.hpp"
#include "toolchain/x86asm/x86asm.hpp"

namespace cb::build::assembly {

namespace {

// OMF's records, comments and kinds of fixups that are looked at here.
constexpr std::uint8_t kFileName = 0x80, kComment = 0x88, kSegment = 0x98, kFixups = 0x9C, kData = 0xA0;
constexpr std::uint8_t kLinkerDirective = 0xFE, kDataInCode = 0xFD, kPassTwo = 0xA2;
constexpr std::uint8_t kFarAddress = 3, kOffset32 = 9;

bool is_name_character(char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_' || c == '$' || c == '@' || c == '?' || c == '.'; }

// A line without its comment.
std::string_view without_comment(std::string_view line) {
    char quote = 0;
    for (std::size_t i = 0; i < line.size(); ++i) {
        if (quote != 0) {
            if (line[i] == quote) quote = 0;
        } else if (line[i] == '\'' || line[i] == '"') {
            quote = line[i];
        } else if (line[i] == ';') {
            return line.substr(0, i);
        }
    }
    return line;
}

// The first word of `rest`, taken off it with the blanks behind it.
std::string_view take_word(std::string_view& rest) {
    std::size_t end = 0;
    while (end < rest.size() && !text::is_space(rest[end])) ++end;
    const std::string_view word = rest.substr(0, end);
    rest = text::trim(rest.substr(end));
    return word;
}

std::vector<std::string_view> parts(std::string_view list) {
    std::vector<std::string_view> out;
    char quote = 0;
    std::size_t from = 0;
    for (std::size_t i = 0; i <= list.size(); ++i) {
        if (i == list.size() || (quote == 0 && list[i] == ',')) {
            out.push_back(text::trim(list.substr(from, i - from)));
            from = i + 1;
        } else if (quote != 0) {
            if (list[i] == quote) quote = 0;
        } else if (list[i] == '\'' || list[i] == '"') {
            quote = list[i];
        }
    }
    return out;
}

// st(1) as st1, st as st0.
std::string with_register_names(std::string_view line) {
    std::string out;
    for (std::size_t i = 0; i < line.size();) {
        const bool begins = i == 0 || !is_name_character(line[i - 1]);
        if (!begins || !text::iequals(line.substr(i, 2), "st") || (i + 2 < line.size() && is_name_character(line[i + 2]))) {
            out.push_back(line[i++]);
            continue;
        }
        i += 2;
        if (i + 2 < line.size() && line[i] == '(' && line[i + 1] >= '0' && line[i + 1] <= '7' && line[i + 2] == ')') {
            out += std::format("st{}", line[i + 1]);
            i += 3;
        } else {
            out += "st0";
        }
    }
    return out;
}

constexpr std::array<std::string_view, 16> kRegisters = {"ax", "bx", "cx", "dx", "si", "di", "bp", "sp", "al", "ah", "bl", "bh", "cl", "ch", "dl", "dh"};

bool is_register(std::string_view word) {
    const std::string name = text::lower(word);
    const std::string_view inner = name.size() == 3 && name.front() == 'e' ? std::string_view(name).substr(1) : std::string_view(name);
    return std::find(kRegisters.begin(), kRegisters.end(), inner) != kRegisters.end();
}

// A number as MASM writes it: 12, 0Ch, -4.
std::optional<std::int64_t> number_of(std::string_view word) {
    const bool negative = word.starts_with('-');
    if (negative) word.remove_prefix(1);
    const bool hex = !word.empty() && (word.back() == 'h' || word.back() == 'H');
    if (hex) word.remove_suffix(1);
    const auto value = text::parse_int<std::uint32_t>(word, hex ? 16 : 10);
    if (!value) return std::nullopt;
    return negative ? -static_cast<std::int64_t>(*value) : static_cast<std::int64_t>(*value);
}

// Of two encodings of one instruction, the one that MASM and wasm take.
std::string as_masm_encodes(std::string_view name, std::string_view operands, std::string_view line) {
    constexpr std::array<std::string_view, 8> kArithmetic = {"add", "or", "adc", "sbb", "and", "sub", "xor", "cmp"};
    const std::vector<std::string_view> each = parts(operands);
    if (name == "int" && each.size() == 1 && number_of(each[0]) == 3) return "int3";
    if (name == "push" && each.size() == 1) {
        const auto value = number_of(each[0]);
        if (value && (*value > 0xFFFF || *value < 0)) return std::format("push dword {}", each[0]);
    }
    if (each.size() != 2) return std::string(line);
    if (name == "xchg" && is_register(each[0]) && is_register(each[1])) return std::format("xchg {}, {}", each[1], each[0]);
    if (text::iequals(each[0], "ax") && std::find(kArithmetic.begin(), kArithmetic.end(), name) != kArithmetic.end()) {
        const auto value = number_of(each[1]);
        if (value && ((*value >= -128 && *value <= 127) || (*value >= 0xFF80 && *value <= 0xFFFF))) return std::format("{} ax, byte {}", name, *value > 127 ? *value - 0x10000 : *value);
    }
    return std::string(line);
}

// The text in x86asm's words.
class Rewriter {
public:
    explicit Rewriter(std::string_view text) {
        for (const std::string_view line : text::split(text, '\n')) {
            ++line_;
            if (!ended_) rewrite(text::trim(without_comment(line)));
        }
    }

    std::string source;
    std::vector<std::size_t> from;                     // for each of its lines, the line it came from
    std::vector<std::pair<std::size_t, std::string>> refused;
    std::set<std::size_t> data;                        // the lines of the text that are data
    bool has_segment = false, has_code = false;

private:
    void put(std::string line) {
        source += line;
        source.push_back('\n');
        from.push_back(line_);
    }
    void refuse(std::string_view what) { refused.emplace_back(line_, what); }
    void rewrite(std::string_view line);
    void segment(std::string_view name, std::string_view how);
    void values(std::string_view directive, std::string_view list);
    void instruction(std::string_view line);
    void origin(std::string_view to);

    std::size_t back_ = 0;   // how far before the place reached the next labels are (`org $-1`)
    std::size_t line_ = 0;
    bool ended_ = false;
};

void Rewriter::segment(std::string_view name, std::string_view how) {
    std::string align = "align=16", combine = "private", width = "use16", segment_class;
    while (!how.empty()) {
        if (how.front() == '\'') {
            segment_class = std::string(text::trim(how, "' "));
            break;
        }
        const std::string word = text::lower(take_word(how));
        constexpr std::array<std::pair<std::string_view, int>, 5> kAlignments = {{{"byte", 1}, {"word", 2}, {"dword", 4}, {"para", 16}, {"page", 256}}};
        const auto known = std::find_if(kAlignments.begin(), kAlignments.end(), [&](const auto& a) { return a.first == word; });
        if (known != kAlignments.end()) align = std::format("align={}", known->second);
        else if (word == "public" || word == "private" || word == "stack" || word == "common") combine = word;
        else if (word == "use16" || word == "use32") width = word;
        else return refuse("a segment that is " + word);
    }
    has_segment = true;
    put(std::format("segment {} {} {} {}{}", name, align, combine, width, segment_class.empty() ? std::string() : " class=" + segment_class));
    put(width == "use16" ? "bits 16" : "bits 32");
}

// Data: an address stands in `dd` as it is, and a string's characters stay.
void Rewriter::values(std::string_view directive, std::string_view list) {
    data.insert(line_);
    const std::size_t dup = text::lower(list).find(" dup");
    if (dup == std::string::npos || list.find('\'') < dup) return put(std::format("{} {}", directive, list));
    const std::string_view value = text::trim(list.substr(dup + 4));
    if (value.size() < 2 || value.front() != '(' || value.back() != ')' || value.find(',') != std::string_view::npos) return refuse("data repeated in another way");
    put(std::format("times {} {} {}", text::trim(list.substr(0, dup)), directive, value.substr(1, value.size() - 2)));
}

void Rewriter::instruction(std::string_view line) {
    has_code = true;
    std::string_view rest = line;
    const std::string name = text::lower(take_word(rest));
    if (name == "call" || name == "jmp") {
        std::string_view target = rest;
        if (text::iequals(take_word(target), "far")) {
            if (!text::iequals(take_word(target), "ptr") || target.empty() || target.find('[') != std::string_view::npos) return refuse("a far call of something else than a name");
            put(name == "call" ? "db 9Ah" : "db 0EAh");   // (the two are one far address in the object: x86asm's own form is two fixups)
            return put(std::format("dd {}", target));
        }
    }
    put(with_register_names(as_masm_encodes(name, rest, line)));
}

// `org $-1`, a label and `org $+1`: a label inside the instruction before it.
void Rewriter::origin(std::string_view to) {
    const bool back = to.starts_with("$-"), forth = to.starts_with("$+");
    const auto by = back || forth ? number_of(to.substr(2)) : std::nullopt;
    if (!by || *by < 0 || (back ? back_ != 0 : static_cast<std::size_t>(*by) != back_)) return refuse("an org that is not a label's inside an instruction");
    back_ = back ? static_cast<std::size_t>(*by) : 0;
}

void Rewriter::rewrite(std::string_view line) {
    if (line.empty()) return;
    if (const std::size_t colon = line.find(':'); colon != std::string_view::npos && std::all_of(line.begin(), line.begin() + static_cast<std::ptrdiff_t>(colon), is_name_character)) {
        if (back_ != 0) put(std::format("{} equ $-{}", line.substr(0, colon), back_));
        else put(std::string(line.substr(0, colon + 1)));
        line = text::trim(line.substr(colon + 1));
        if (line.empty()) return;
    }
    std::string_view rest = line;
    const std::string_view first = take_word(rest);
    const std::string word = text::lower(first);
    if (word.front() == '.') {   // which processor: every instruction is known
        if (word.size() < 2 || word[1] < '0' || word[1] > '9') refuse("the directive " + word);
        return;
    }
    if (word == "assume") return;
    if (word == "org") return origin(rest);
    if (back_ != 0) return refuse("something else than a label inside an instruction");
    if (word == "end") {
        ended_ = true;
        return;
    }
    if (word == "public") {
        for (const std::string_view name : parts(rest)) put(std::format("global {}", name));
        return;
    }
    if (word == "extrn") {
        for (const std::string_view name : parts(rest)) put(std::format("extern {}", name.substr(0, name.find(':'))));
        return;
    }
    if (word == "db" || word == "dw" || word == "dd") return values(word, rest);
    std::string_view behind = rest;
    const std::string second = text::lower(take_word(behind));
    if (second == "segment") return segment(first, behind);
    if (second == "ends" || second == "endp") return;
    if (second == "proc" || second == "label") return put(std::format("{}:", first));
    if (second == "equ") return put(std::format("{} equ {}", first, behind));
    instruction(line);
}

// Where each line of the source that made bytes begins, out of x86asm's listing ("    12 0000002A B80000  ...").
std::vector<Assembled::Line> lines_of(ByteView listing, const std::vector<std::size_t>& from) {
    std::vector<Assembled::Line> out;
    const std::string_view text(reinterpret_cast<const char*>(listing.data()), listing.size());
    std::size_t before = 0;
    for (std::string_view line : text::split(text, '\n')) {
        line = text::trim(line);
        const auto number = text::parse_int<std::size_t>(take_word(line));
        const std::string_view where = take_word(line);
        if (!number || *number == 0 || *number > from.size() || *number == before || where.size() != 8) continue;
        const auto offset = text::parse_int<std::uint32_t>(where, 16);
        if (!offset) continue;
        before = *number;   // (more bytes of a long line follow under its number)
        const std::size_t source = from[*number - 1];
        if (out.empty() || out.back().line != source) out.push_back({source, *offset});
    }
    return out;
}

void put_record(Bytes& out, std::uint8_t kind, ByteView body) {
    const std::size_t start = out.size(), size = body.size() + 1;
    out.push_back(kind);
    out.push_back(static_cast<std::uint8_t>(size));
    out.push_back(static_cast<std::uint8_t>(size >> 8));
    out.insert(out.end(), body.begin(), body.end());
    unsigned sum = 0;
    for (std::size_t i = start; i < out.size(); ++i) sum += out[i];
    out.push_back(static_cast<std::uint8_t>(0u - sum));
}

// A FIXUPP record's 32-bit offsets as far addresses.
void with_far_addresses(Bytes& body) {
    std::size_t at = 0;
    const auto index = [&] { at += (body.at(at) & 0x80) != 0 ? 2 : 1; };
    while (at < body.size()) {
        const std::uint8_t first = body[at];
        if ((first & 0x80) == 0) {   // a thread
            ++at;
            if ((first & 0x40) == 0 || (first >> 2 & 7) < 3) index();
            continue;
        }
        if ((first >> 2 & 15) == kOffset32) body[at] = static_cast<std::uint8_t>((first & ~(15 << 2)) | kFarAddress << 2);
        at += 2;
        const std::uint8_t how = body.at(at++);
        if ((how & 0x80) == 0 && (how >> 4 & 7) < 3) index();
        if ((how & 0x08) == 0) index();
        if ((how & 0x04) == 0) at += 2;
    }
}

// The operand size before a segment and behind a repetition, as MASM and wasm write them: x86asm has them the other way round.
void order_prefixes(Bytes& object, const Rewriter& text, const std::vector<Assembled::Line>& lines) {
    std::vector<std::size_t> place;   // where each byte of the segment is in the object (an instruction may stand in two records)
    for (std::size_t at = 0; at + 6 < object.size();) {
        const std::size_t end = at + 2 + (object[at + 1] | static_cast<std::size_t>(object[at + 2]) << 8);   // (of its checksum)
        if (object[at] == kData && end < object.size()) {
            std::size_t offset = object[at + 4] | static_cast<std::size_t>(object[at + 5]) << 8;
            place.resize(std::max(place.size(), offset + end - at - 6));
            for (std::size_t i = at + 6; i < end; ++i) place[offset++] = i;
        }
        at = end + 1;
    }
    for (const Assembled::Line& line : lines) {
        if (text.data.contains(line.line) || line.offset + std::size_t{1} >= place.size() || place[line.offset] == 0 || place[line.offset + 1] == 0) continue;
        std::uint8_t &first = object[place[line.offset]], &second = object[place[line.offset + 1]];
        const bool segment = first == 0x26 || first == 0x2E || first == 0x36 || first == 0x3E || first == 0x64 || first == 0x65;
        if ((segment && second == 0x66) || (first == 0x66 && (second == 0xF2 || second == 0xF3))) std::swap(first, second);
    }
}

// The object as the linker wants it.
Bytes finished(Bytes object, const Rewriter& text, const std::vector<Assembled::Line>& lines, std::string_view file_name) {
    if (text.has_code) order_prefixes(object, text, lines);
    std::uint32_t length = 0;
    Bytes out;
    // (far calls into the segment itself may become near ones, wherever there are instructions, and not data)
    const auto put_data_places = [&] {
        for (std::size_t i = 0; i < lines.size();) {
            if (!text.data.contains(lines[i].line)) {
                ++i;
                continue;
            }
            const std::uint32_t start = lines[i].offset;
            while (i < lines.size() && text.data.contains(lines[i].line)) ++i;
            const std::uint32_t end = i < lines.size() ? lines[i].offset : length;
            const Bytes body = {0x80, kDataInCode, 's', 1, static_cast<std::uint8_t>(start), static_cast<std::uint8_t>(start >> 8), static_cast<std::uint8_t>(end),
                                static_cast<std::uint8_t>(end >> 8)};
            put_record(out, kComment, body);
        }
    };
    for (std::size_t at = 0; at + 3 <= object.size();) {
        const std::uint8_t kind = object[at];
        const std::size_t size = object[at + 1] | static_cast<std::size_t>(object[at + 2]) << 8;
        if (size == 0 || at + 3 + size > object.size()) break;
        Bytes body(object.begin() + static_cast<std::ptrdiff_t>(at + 3), object.begin() + static_cast<std::ptrdiff_t>(at + 2 + size));
        at += 3 + size;
        if (kind == kFileName) {
            const std::string_view name = file_name.substr(0, 255);
            body.assign(1, static_cast<std::uint8_t>(name.size()));
            body.insert(body.end(), name.begin(), name.end());
        }
        if (kind == kFixups) with_far_addresses(body);
        put_record(out, kind, body);
        if (!text.has_code) continue;
        if (kind == kSegment) {
            length = body.at(1) | static_cast<std::uint32_t>(body.at(2)) << 8;
            put_record(out, kComment, Bytes{0x80, kLinkerDirective, 'O', 1});
        } else if (kind == kComment && body.size() > 1 && body[1] == kPassTwo) {
            put_data_places();
        }
    }
    return out;
}

}  // namespace

Assembled assemble_own(std::string_view text, std::string_view file_name) {
    Assembled out;
    const Rewriter rewritten(text);
    const std::string name(file_name);
    for (const auto& [line, what] : rewritten.refused) out.log += std::format("{}({}): Error! {}\n", name, line, what);
    if (!rewritten.refused.empty()) return out;
    x86asm::Request request;
    request.cwd = "C:/assembly";
    request.args = {"-f", "obj", "-w-all", "-o", "o.obj", "-l", "o.lst", "s.asm"};
    if (rewritten.has_segment) request.args.insert(request.args.begin(), "--masm");   // (it would take a public number for a word of its own)
    request.files["C:/assembly/s.asm"] = Bytes(rewritten.source.begin(), rewritten.source.end());
    const x86asm::Result made = x86asm::assemble(request);
    const auto object = made.files.find("o.obj");
    const auto listing = made.files.find("o.lst");
    if (made.exit != 0 || object == made.files.end() || listing == made.files.end()) {
        for (const std::string_view said : text::split(made.messages, '\n')) {   // "s.asm:12: error: ..."
            std::string_view rest = text::trim(said);
            if (rest.empty()) continue;
            std::size_t line = 0;
            if (rest.starts_with("s.asm:")) {
                rest.remove_prefix(6);
                const auto number = text::parse_int<std::size_t>(rest.substr(0, rest.find(':')));
                if (number && *number >= 1 && *number <= rewritten.from.size()) line = rewritten.from[*number - 1];
                rest = text::trim(rest.substr(std::min(rest.size(), rest.find(':') + 1)));
                if (rest.starts_with("error:")) rest = text::trim(rest.substr(6));
            }
            out.log += std::format("{}({}): Error! {}\n", name, line, rest);
        }
        if (out.log.empty()) out.log = name + "(0): Error! nothing was made\n";
        return out;
    }
    out.lines = lines_of(listing->second, rewritten.from);
    out.object = finished(object->second, rewritten, out.lines, file_name);
    return out;
}

}  // namespace cb::build::assembly
