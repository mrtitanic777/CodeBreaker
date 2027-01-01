// cb-unity: alone (helpers named for what they do here)
#include "source/dos_image.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <utility>

#include "core/bytes_read.hpp"
#include "core/regex.hpp"
#include "core/text.hpp"

namespace cb::source::dos_image {

namespace dos = cb::formats::dos;

namespace {


bool is_prefix_byte(std::uint8_t b) {
    return b == 0x26 || b == 0x2E || b == 0x36 || b == 0x3E || b == 0x64 || b == 0x65 || b == 0x66 || b == 0x67 || b == 0xF0 ||
           b == 0xF2 || b == 0xF3;
}

// The width of the displacement a near jump or call carries, 0 for any other instruction: the one-operand relative forms
// (call, jmp, the conditional jumps, loop and jcxz). A 66 prefix makes the call and jmp displacements and the long conditional
// ones 32 bits wide.
std::size_t displacement_width(ByteView code) {
    std::size_t k = 0;
    bool wide = false;
    for (; k < code.size() && is_prefix_byte(code[k]); ++k) {
        if (code[k] == 0x66) wide = true;   // (every prefix is stepped over, whether or not one before it was a 66)
    }
    if (k >= code.size()) return 0;
    const std::uint8_t op = code[k];
    if (op == 0xE8 || op == 0xE9) return wide ? 4 : 2;
    if (op == 0xEB || (op >= 0x70 && op <= 0x7F) || (op >= 0xE0 && op <= 0xE3)) return 1;
    if (op == 0x0F && k + 1 < code.size() && code[k + 1] >= 0x80 && code[k + 1] <= 0x8F) return wide ? 4 : 2;
    return 0;
}

// The displacement as capstone resolved it in 16-bit code: the low 16 bits, signed.
std::int64_t displacement(ByteView instruction, std::size_t width) {
    std::uint32_t raw = 0;
    for (std::size_t i = 0; i < width; ++i) raw |= static_cast<std::uint32_t>(instruction[instruction.size() - width + i]) << (8 * i);
    if (width == 1) return static_cast<std::int8_t>(raw & 0xFF);
    return static_cast<std::int16_t>(raw & 0xFFFF);
}

// `[0x1234]` alone in brackets is an address in the data segment, which the assembler reads as a number unless the segment is said.
std::string say_data_segment(std::string_view operands) {
    static const Regex bare_bracket(R"((?<![a-z]:)\[(0x[0-9a-f]+)\])");
    return bare_bracket.replace_all(operands, "ds:[$1]");
}

std::string left(std::string_view s, std::size_t width) { return std::format("{:<{}}", s, width); }

// A text as comment lines of at most 120 columns.
std::vector<std::string> said_in_lines(std::string_view said) {
    constexpr std::size_t kColumns = 118;
    std::vector<std::string> lines;
    std::string line;
    for (const std::string_view word : text::split(said, ' ')) {
        if (!line.empty() && line.size() + 1 + word.size() > kColumns) lines.push_back("; " + std::exchange(line, {}));
        line += (line.empty() ? "" : " ") + std::string(word);
    }
    if (!line.empty()) lines.push_back("; " + line);
    return lines;
}

}  // namespace

DosImage::DosImage(const dos::Program& program, std::string name, const symbols::dos_interrupts::ServiceTable& services,
                   const platforms::Decoder& decoder)
    : program_(program), name_(std::move(name)), image_(program.image) {
    const std::uint32_t load = program.load_segment;
    origin_ = program.kind == dos::Kind::Com ? 0x100 : 0;   // a .COM file sits behind its program prefix
    for (const std::uint32_t a : program.relocations) relocated_.insert(a - program.base);
    std::set<std::uint32_t> segs;
    for (const std::uint32_t a : relocated_)
        if (a + 2 <= image_.size()) segs.insert((endian::le16(image_, a) - load) & 0xFFFF);
    // a program with a header of its own (a driver may be linked as one too), or bytes as they load
    flat_ = !(program.kind != dos::Kind::Com && !program.spans.empty() && program.spans[0].label == "program");
    if (!flat_) {
        segs.insert((program.cs - load) & 0xFFFF);
        if (program.sp != 0 && ((program.ss - load) & 0xFFFF) < (image_.size() + 15) / 16) {
            stack_in_ = (program.ss - load) & 0xFFFF;
            segs.insert(*stack_in_);
        }
    }
    top_ = static_cast<std::uint32_t>((image_.size() + 15) / 16);
    std::set<std::uint32_t> kept{0};
    for (const std::uint32_t s : segs)
        if (s < top_) kept.insert(s);
    segments_.assign(kept.begin(), kept.end());

    rom_ = load != dos::kLoadSegment && !flat_ && segments_.size() == 2;
    if (rom_) {
        rom_start_ = segments_[1] * 16;
        const auto& roms = rom_notes::RomNames::standard().roms;
        if (const auto known = roms.find(rom_notes::rom_digest(ByteView(image_).subspan(rom_start_))); known != roms.end()) known_rom_ = &known->second;
    }
    if (known_rom_ == nullptr) {
        analysis_ = analyze::dos_functions::discover(program);
    } else {
        dos::Program known = program;
        for (const std::uint32_t at : known_rom_->segments) known.code_bases.push_back(program.base + rom_start_ + at);
        for (const std::uint32_t at : known_rom_->starts) known.code_starts.push_back(program.base + rom_start_ + at);
        code_bases_ = known.code_bases;
        analysis_ = analyze::dos_functions::discover(known);
    }
    for (const auto& [address, f] : analysis_.functions) {
        const std::uint32_t at = address - program.base;
        names_[at] = rom_ && at >= rom_start_ && f.name.starts_with("sub_") ? std::format("sub_{:04X}", rom_offset(at)) : f.name;
    }
    if (!flat_) entry_ = (((program.cs - load) & 0xFFFF) << 4) + program.ip;
    for (const auto& [at, n] : names_) labels_.insert(at);
    if (entry_) labels_.insert(*entry_);
    for (const analyze::dos_functions::Interrupt& i : analysis_.interrupts) {
        const symbols::dos_interrupts::Service s = services.name(i.number, i.ah ? std::optional<std::uint32_t>(*i.ah) : std::nullopt,
                                                                 i.al ? std::optional<std::uint32_t>(*i.al) : std::nullopt);
        calls_[i.address - program.base] = s.name + (!s.arguments.empty() && s.exact ? "(" + s.arguments + ")" : std::string());
    }
    decode_instructions(decoder);
    divide();
    if (rom_) {
        find_32bit_code();
        name_rom();
    }
}

// ---- decoding the code the analysis found --------------------------------------------------------------------------------

void DosImage::decode_instructions(const platforms::Decoder& decoder) {
    const std::size_t size = image_.size();
    for (std::size_t at = 0; at < size; ++at) {
        if (at >= analysis_.bytes.size() || analysis_.bytes[at] != analyze::dos_functions::ByteClass::Code) continue;
        Bytes window(image_.begin() + static_cast<std::ptrdiff_t>(at), image_.begin() + static_cast<std::ptrdiff_t>(std::min(at + 16, size)));
        std::optional<std::uint32_t> where;
        for (std::size_t x = at; x < std::min(at + 15, size); ++x) {
            if (!relocated_.contains(static_cast<std::uint32_t>(x))) continue;
            const std::size_t i = x - at;
            window[i] = kSegmentMark & 0xFF;
            if (i + 1 < window.size()) window[i + 1] = kSegmentMark >> 8;
            where = static_cast<std::uint32_t>(x);
            break;
        }
        const std::vector<platforms::Insn> decoded = decoder.disasm(window, at & 0xFFFF, 1);
        if (decoded.empty() || at + decoded[0].size > size) continue;
        const platforms::Insn& insn = decoded[0];
        if (where && !(at <= *where && *where + 2 <= at + insn.size)) where.reset();
        bool several = false;   // more than one relocated word: written as bytes
        for (std::size_t x = at; x < at + insn.size; ++x)
            if ((!where || x != *where) && relocated_.contains(static_cast<std::uint32_t>(x))) several = true;
        if (several) continue;

        std::optional<std::uint32_t> target;
        const std::size_t width = displacement_width(ByteView(window.data(), insn.size));
        if (width != 0 && !where && window[0] != 0x9A && window[0] != 0xEA) {
            std::int64_t t = static_cast<std::int64_t>(at) + insn.size + displacement(ByteView(window.data(), insn.size), width);
            if (rom_ && at >= rom_start_) t = rom_start_ + ((t - rom_start_) & 0xFFFF);   // (a ROM fills its segment: its jumps go round the end)
            if (t >= 0 && t < static_cast<std::int64_t>(size) && segment_of(static_cast<std::uint32_t>(t)) == segment_of(static_cast<std::uint32_t>(at))) {
                target = static_cast<std::uint32_t>(t);
                labels_.insert(*target);
            }
        }
        ins_[static_cast<std::uint32_t>(at)] =
            Instruction{Bytes(image_.begin() + static_cast<std::ptrdiff_t>(at), image_.begin() + static_cast<std::ptrdiff_t>(at + insn.size)),
                        insn.mnemonic, insn.op_str, target, where};
    }
    // an instruction something jumps into the middle of is not written as one
    std::vector<std::uint32_t> drop;
    for (const auto& [at, i] : ins_)
        for (std::size_t x = at + 1; x < at + i.bytes.size(); ++x)
            if (labels_.contains(static_cast<std::uint32_t>(x))) {
                drop.push_back(at);
                break;
            }
    for (const std::uint32_t at : drop) ins_.erase(at);
    for (bool again = true; again;) {
        again = false;
        std::set<std::uint32_t> inside;
        for (const auto& [at, i] : ins_)
            for (std::size_t x = at + 1; x < at + i.bytes.size(); ++x) inside.insert(static_cast<std::uint32_t>(x));
        for (auto it = ins_.begin(); it != ins_.end();) {
            if (it->second.target && inside.contains(*it->second.target)) {
                it = ins_.erase(it);
                again = true;
            } else {
                ++it;
            }
        }
    }
}

// A stretch of the program no relocated word divides can be longer than a segment may be (COMMAND.COM's code is one such stretch
// of 75K): the original's segments were set up by the program itself, at run time. For the assembler it is divided where it can be --
// at a paragraph no jump or call reaches across and no instruction lies over -- which changes no byte: everything inside refers to
// its own half by label or by number.
void DosImage::divide() {
    const std::int64_t img_end = static_cast<std::int64_t>(image_.size());
    const auto reach_of = [&] {
        std::vector<std::pair<std::int64_t, std::int64_t>> reach;
        for (const auto& [at, i] : ins_)
            if (i.target) reach.emplace_back(std::min<std::int64_t>(at, *i.target), std::max<std::int64_t>(at, *i.target));
        return reach;
    };
    auto reach = reach_of();
    std::set<std::int64_t> inside;
    for (const auto& [at, i] : ins_)
        for (std::size_t x = at + 1; x < at + i.bytes.size(); ++x) inside.insert(static_cast<std::int64_t>(x));
    for (bool again = true; again;) {
        again = false;
        for (std::size_t k = 0; k < segments_.size(); ++k) {
            const std::int64_t lo = static_cast<std::int64_t>(segments_[k]) * 16;
            const std::int64_t hi = k + 1 < segments_.size() ? static_cast<std::int64_t>(segments_[k + 1]) * 16 : img_end;
            if (hi - lo <= (rom_ ? 0x10000 : std::int64_t{kSegmentSpan})) continue;
            std::optional<std::int64_t> cut, fewest;
            for (std::int64_t b = (lo + kSegmentSpan) & ~std::int64_t{15}; b > lo + 0x1000; b -= 16) {
                if (inside.contains(b) || relocated_.contains(static_cast<std::uint32_t>(b)) || relocated_.contains(static_cast<std::uint32_t>(b - 1))) continue;
                std::int64_t n = 0;
                for (const auto& [a, z] : reach)
                    if (a < b && b <= z && lo <= a && z < hi) ++n;
                if (!fewest || n < *fewest) {
                    cut = b;
                    fewest = n;
                }
                if (n == 0) break;
            }
            if (!cut) return;   // it cannot be divided: left as it is
            if (*fewest != 0) {
                // every place is jumped across (the DOS kernel's code runs in a segment of its own at run time): the few jumps
                // across the place chosen are written as bytes
                for (auto& [at, i] : ins_) {
                    if (i.target && std::min<std::int64_t>(at, *i.target) < *cut && *cut <= std::max<std::int64_t>(at, *i.target)) {
                        i.target.reset();
                        crossing_.insert(at);
                    }
                }
                reach = reach_of();
            }
            segments_.push_back(static_cast<std::uint32_t>(*cut / 16));
            std::sort(segments_.begin(), segments_.end());
            segments_.erase(std::unique(segments_.begin(), segments_.end()), segments_.end());
            again = true;
            break;
        }
    }
}

bool DosImage::starts_frame(std::uint32_t at) const {   // `push ebp` / `mov ebp, esp`
    return at + 3 <= image_.size() && image_[at] == 0x55 && image_[at + 1] == 0x8B && image_[at + 2] == 0xEC;
}

// The 32-bit code from `at`: everything its jumps and calls reach. False unless all of it is code in bytes no sure code has taken, it ends,
// and one of its near jumps or calls (whose offsets are four bytes long there) leads to an instruction of its own, or it begins as a C function
// does and reads what it was given at [ebp + 8] and up.
bool DosImage::is_32bit_code(const platforms::Decoder& decoder, std::uint32_t at, std::map<std::uint32_t, Instruction>& out, bool sure) const {
    constexpr std::size_t kLeast = 8;
    std::vector<std::uint32_t> work{at};
    bool ended = false, linked = false;
    const bool frame = starts_frame(at);
    std::size_t given = 0;
    while (!work.empty()) {
        std::uint32_t x = work.back();
        work.pop_back();
        if (x != at && analysis_.functions.contains(x + program_.base) && ins_.contains(x)) continue;   // (a routine that is the same code in 16 and in 32 bits)
        for (bool on = true; on && !out.contains(x);) {
            if (const auto known = ins_.find(x); known != ins_.end() && known->second.wide) break;
            if (x < rom_start_ || x + 1 >= image_.size()) return false;
            const Bytes window(image_.begin() + x, image_.begin() + static_cast<std::ptrdiff_t>(std::min<std::size_t>(x + 16, image_.size())));
            if ((window[0] == 0 && window[1] == 0) || (window[0] == 0xFF && window[1] == 0xFF)) return false;
            const std::vector<platforms::Insn> decoded = decoder.disasm(window, rom_offset(x), 1);
            if (decoded.empty() || x + decoded[0].size > image_.size()) return false;
            const platforms::Insn& insn = decoded[0];
            for (std::uint32_t k = x; k < x + insn.size; ++k)
                if ((analysis_.bytes[k] != analyze::dos_functions::ByteClass::Unknown && analysis_.guessed[k] == 0) || (k != x && out.contains(k))) return false;
            Instruction i{Bytes(window.begin(), window.begin() + static_cast<std::ptrdiff_t>(insn.size)), insn.mnemonic, insn.op_str, std::nullopt, std::nullopt, true};
            const std::uint8_t op = i.bytes[0];
            const bool long_branch = i.bytes.size() == 6 && op == 0x0F && (i.bytes[1] & 0xF0) == 0x80, long_jump = i.bytes.size() == 5 && (op == 0xE8 || op == 0xE9);
            const bool short_jump = i.bytes.size() == 2 && ((op & 0xF0) == 0x70 || op == 0xEB || (op >= 0xE0 && op <= 0xE3));
            if (long_branch || long_jump || short_jump) {
                const std::int64_t by = short_jump ? static_cast<std::int8_t>(i.bytes[1]) : static_cast<std::int32_t>(endian::le32(i.bytes, i.bytes.size() - 4));
                const std::int64_t to = static_cast<std::int64_t>(x) + insn.size + by;
                if (to < rom_start_ || to >= static_cast<std::int64_t>(image_.size())) return false;
                i.target = static_cast<std::uint32_t>(to);
                work.push_back(*i.target);
                linked = linked || !short_jump;
            }
            if (frame && i.operands.find("[ebp + ") != std::string::npos) ++given;
            const bool stops = op == 0xC3 || op == 0xCB || op == 0xCF || op == 0xC2 || op == 0xCA;
            ended = ended || stops;
            on = !stops && op != 0xE9 && op != 0xEB && op != 0xEA && op != 0xF4 && !(op == 0xFF && ((i.bytes[1] >> 3) & 7) >= 4);
            const std::uint32_t next = x + static_cast<std::uint32_t>(insn.size);
            out.emplace(x, std::move(i));
            x = next;
        }
    }
    for (const auto& [x, i] : out)   // (no instruction lies over the start of another)
        for (std::uint32_t k = x + 1; k < x + i.bytes.size(); ++k)
            if (out.contains(k)) return false;
    return sure ? ended : ended && (linked || given >= 2) && out.size() >= kLeast;
}

void DosImage::find_32bit_code() {
    const platforms::Decoder decoder = platforms::Decoder::open(platforms::Arch::X86, 32, false);
    const auto free = [this](std::uint32_t at) {   // (16-bit code that was only guessed there gives way: read with the wrong size, its calls lead nowhere)
        if (const auto i = ins_.find(at); i != ins_.end() && i->second.wide) return false;
        return analysis_.bytes[at] == analyze::dos_functions::ByteClass::Unknown || analysis_.guessed[at] != 0;
    };
    const auto take = [this](std::uint32_t at, std::map<std::uint32_t, Instruction>& found) {
        for (const auto& [x, i] : found)
            for (std::uint32_t k = x < 15 ? 0 : x - 15; k < x + i.bytes.size(); ++k) {
                const auto was = ins_.find(k);
                if (was == ins_.end() || was->second.wide || k + was->second.bytes.size() <= x) continue;
                ins_.erase(was);
                names_.erase(k);
                labels_.erase(k);
                analysis_.functions.erase(k + program_.base);
            }
        labels_.insert(at);
        std::set<std::uint32_t> starts{at};
        for (const auto& [x, i] : found) {
            if (!i.target) continue;
            labels_.insert(*i.target);
            if (i.mnemonic == "call") starts.insert(*i.target);
        }
        for (const std::uint32_t x : starts) {
            analyze::dos_functions::Function f;
            f.address = x + program_.base;
            f.name = names_[x] = std::format("sub_{:04X}", rom_offset(x));
            analysis_.functions.emplace(f.address, f);
        }
        ins_.merge(found);
    };
    if (known_rom_ != nullptr)
        for (const std::uint32_t at : known_rom_->starts32)
            if (std::map<std::uint32_t, Instruction> found; free(rom_start_ + at) && is_32bit_code(decoder, rom_start_ + at, found, true)) take(rom_start_ + at, found);
    bool behind = false;   // behind the end of other code, where the next routine starts
    for (std::uint32_t at = rom_start_; at + 1 < image_.size(); ++at) {
        if (!free(at)) {
            behind = true;
            if (const auto i = ins_.find(at); i != ins_.end()) at += static_cast<std::uint32_t>(i->second.bytes.size()) - 1;
            continue;
        }
        const std::uint8_t last = at > rom_start_ ? image_[at - 1] : std::uint8_t{0};
        if (!behind && !labels_.contains(at) && !starts_frame(at) && last != 0xC3 && last != 0xCB && last != 0x90 && last != 0) continue;
        behind = false;
        std::map<std::uint32_t, Instruction> found;
        if (!is_32bit_code(decoder, at, found)) continue;
        take(at, found);
        --at;
    }
}

// A ROM's code with what it works on by name: its hardware, the BIOS's variables, its own routines and tables (rom_notes.hpp).
void DosImage::name_rom() {
    // What sure code reads as data is no code, whatever it looked like: the guessed instructions from there on go back to bytes.
    const auto guessed = [this](std::uint32_t at) { return at < analysis_.guessed.size() && analysis_.guessed[at]; };
    std::set<std::uint32_t> read;
    for (const auto& [at, i] : ins_)
        if (at >= rom_start_ && !guessed(at))
            if (const auto place = rom_notes::rom_place({i.bytes, i.mnemonic, i.operands, i.target})) read.insert(code_segment(at) + *place);
    if (known_rom_ != nullptr)   // (a known table is no code up to the next place with a name)
        for (const std::uint32_t at : known_rom_->data) {
            const auto next = known_rom_->places.upper_bound(at);
            const std::uint32_t end = next != known_rom_->places.end() ? rom_start_ + next->first : static_cast<std::uint32_t>(image_.size());
            for (std::uint32_t x = rom_start_ + at; x < end && (!ins_.contains(x) || guessed(x)); ++x) {
                ins_.erase(x);
                names_.erase(x);
                analysis_.functions.erase(x + program_.base);
                if (x != rom_start_ + at) labels_.erase(x);
            }
        }
    for (const std::uint32_t at : read) {
        std::uint32_t x = at;
        for (auto i = ins_.find(x); i != ins_.end() && guessed(x) && (x == at || !labels_.contains(x)); i = ins_.find(x)) {
            x += static_cast<std::uint32_t>(i->second.bytes.size());
            ins_.erase(i);
        }
        if (x != at && analysis_.functions.erase(at + program_.base) != 0) {
            names_.erase(at);
            labels_.erase(at);
        }
    }
    std::set<std::uint32_t> inside;
    for (bool again = true; again;) {
        std::map<std::uint32_t, rom_notes::Insn> code;
        std::set<std::uint32_t> called, starts, functions;
        std::map<std::uint32_t, std::vector<std::uint32_t>> jump_tables;
        inside.clear();
        for (const auto& [at, i] : ins_) {
            if (at < rom_start_) continue;
            const auto target = i.target ? std::optional(rom_offset(*i.target)) : std::nullopt;
            code[rom_offset(at)] = {i.bytes, i.mnemonic, i.operands, target};
            if (target && i.mnemonic == "call") called.insert(*target);
            for (std::size_t x = at + 1; x < at + i.bytes.size(); ++x) inside.insert(static_cast<std::uint32_t>(x));
        }
        for (const auto& [address, f] : analysis_.functions) {
            const std::uint32_t at = address - program_.base;
            if (at < rom_start_) continue;
            functions.insert(rom_offset(at));
            if (f.distance == analyze::dos_functions::Distance::Far || !called.contains(rom_offset(at))) starts.insert(rom_offset(at));
        }
        for (const auto& [address, count] : analysis_.tables)   // (and what its jump tables lead to)
            for (std::size_t k = 0; k < count; ++k) {
                const std::uint32_t at = address - program_.base + 2 * static_cast<std::uint32_t>(k);
                const std::uint32_t to = rom_offset(code_segment(at)) + endian::le16(image_, at);
                if (to >= image_.size() - rom_start_ || inside.contains(rom_start_ + to)) continue;
                jump_tables[rom_offset(address - program_.base)].push_back(to);
                labels_.insert(rom_start_ + to);
                tables_.insert(at);
            }
        const ByteView whole = image_;
        const bool system = program_.cs != 0 && program_.base + rom_start_ == 0xF0000;
        notes_.emplace(code, starts, functions, whole.subspan(rom_start_), rom_notes::RomNames::standard(), system, jump_tables);
        // a text that is shown is no code either, up to its zero byte
        again = false;
        for (const std::uint32_t text : notes_->texts())
            for (std::uint32_t x = rom_start_ + text; x < image_.size() && image_[x] != 0; ++x)
                if (ins_.contains(x) && guessed(x)) {
                    ins_.erase(x);
                    again = true;
                }
        if (!again) break;
        std::set<std::uint32_t> meant;
        for (const auto& [at, i] : ins_)
            if (i.target) meant.insert(*i.target);
        std::erase_if(analysis_.functions, [&](const auto& f) { return f.first - program_.base >= rom_start_ && !ins_.contains(f.first - program_.base); });
        std::erase_if(labels_, [&](std::uint32_t at) {
            return at >= rom_start_ && !meant.contains(at) && !tables_.contains(at) && !analysis_.functions.contains(at + program_.base);
        });
    }
    for (const auto& [at, said] : notes_->names())
        if (!inside.contains(rom_start_ + at)) {
            names_[rom_start_ + at] = said;
            labels_.insert(rom_start_ + at);
        }
    for (const std::uint32_t at : notes_->data()) {
        const std::uint32_t here = rom_start_ + at;
        if (inside.contains(here)) continue;
        if (!labels_.contains(here) && !ins_.contains(here)) names_[here] = std::format("D_{:04X}", at);
        labels_.insert(here);
    }
}

// ---- text ------------------------------------------------------------------------------------------------------------------

std::uint32_t DosImage::segment_of(std::uint32_t at) const {
    std::uint32_t best = 0;
    for (const std::uint32_t s : segments_)
        if (s * 16 <= at) best = s;
    return best;
}

std::map<std::uint32_t, std::string> DosImage::rom_routines() const {
    std::map<std::uint32_t, std::string> out;
    if (!notes_) return out;
    for (const auto& [address, f] : analysis_.functions) {
        const std::uint32_t at = address - program_.base;
        if (const auto i = ins_.find(at); at < rom_start_ || (i != ins_.end() && i->second.wide)) continue;   // (the C is 16-bit code's)
        if (const auto said = notes_->names().find(rom_offset(at)); said != notes_->names().end()) out[address] = said->second;
    }
    return out;
}

std::string DosImage::label(std::uint32_t at) const {
    const auto it = names_.find(at);
    return it != names_.end() && !it->second.empty() ? it->second : rom_ && at >= rom_start_ ? std::format("L_{:04X}", rom_offset(at)) : std::format("L_{:05X}", at);
}

std::string DosImage::seg_name(std::uint32_t value) const {
    std::uint32_t base = 0;
    for (const std::uint32_t s : segments_)
        if (s <= value) base = std::max(base, s);
    return std::format("seg S{:04X}{}", base, value != base ? std::format(" + {}", value - base) : std::string());
}

std::string DosImage::segment_at(std::uint32_t at) const { return seg_name((endian::le16(image_, at) - program_.load_segment) & 0xFFFF); }

// A jump or a loop with a prefix before it (`67 E2 xx`, a loop that counts with ECX): the assembler writes it without.
static bool prefixed_jump(const Instruction& i) {
    static constexpr std::array<std::uint8_t, 7> kPrefixes = {0x67, 0x66, 0x26, 0x2E, 0x36, 0x3E, 0xF2};
    return i.target && i.mnemonic != "jecxz" && std::ranges::find(kPrefixes, i.bytes[0]) != kPrefixes.end();
}

std::optional<std::string> DosImage::mnemonic(std::uint32_t at) const {
    const Instruction& i = ins_.at(at);
    if (i.wide || crossing_.contains(at)) return std::nullopt;
    const std::string probe = i.mnemonic + " ";
    if (const auto op = build::assembly::string_op(probe)) {
        std::string ops = i.operands;
        if (const std::size_t e = ops.find("es:[di]"); e != std::string::npos) ops.erase(e, 7);
        if (!i.where && ops.find(':') == std::string::npos) {
            const std::string s = std::string(op->prefix) + std::string(op->op) + op->width;
            return std::string(text::trim(s));
        }
    }
    if (i.target) {
        if (prefixed_jump(i)) return std::nullopt;   // (raw_lines)
        if (i.mnemonic == "loop" || i.mnemonic == "loope" || i.mnemonic == "loopne" || i.mnemonic == "jcxz" || i.mnemonic == "jecxz")
            return left(i.mnemonic, 6) + " " + label(*i.target);
        return left(i.mnemonic, 6) + " " + (i.bytes.size() == 2 ? "short" : "near ptr") + " " + label(*i.target);
    }
    std::string o = i.operands;
    if (i.where) {
        const std::string marker = std::format("0x{:x}", kSegmentMark);
        const std::size_t m = o.find(marker);
        if (m == std::string::npos) return std::nullopt;
        o = text::replace_all(o, marker, segment_at(*i.where));
    }
    o = say_data_segment(o);
    // (the decoder gives the far pointer these load no size; the assembler wants one)
    if (i.mnemonic == "les" || i.mnemonic == "lds" || i.mnemonic == "lss") o = text::replace_all(o, ", ptr ", ", dword ptr ");
    return std::string(text::rtrim(left(build::assembly::mnemonic(i.mnemonic), 6) + " " + build::assembly::operands(o)));
}

std::uint32_t DosImage::code_segment(std::uint32_t at) const {
    const auto next = std::ranges::upper_bound(code_bases_, program_.base + at);
    return next != code_bases_.begin() ? *std::prev(next) - program_.base : rom_start_;
}

// What a far call or jump of a ROM's code to its own segment goes to, where that is written as a label.
std::optional<std::uint32_t> DosImage::rom_call(std::uint32_t at) const {
    const Instruction& i = ins_.at(at);
    if (!rom_ || i.bytes.size() != 5 || i.where || (i.bytes[0] != 0x9A && i.bytes[0] != 0xEA)) return std::nullopt;
    if (std::uint32_t{endian::le16(i.bytes, 3)} * 16 != program_.base + rom_start_) return std::nullopt;
    const std::uint32_t to = rom_start_ + endian::le16(i.bytes, 1);
    return labels_.contains(to) ? std::optional(to) : std::nullopt;
}

std::vector<std::string> DosImage::raw_lines(std::uint32_t at) const {
    const Instruction& i = ins_.at(at);
    std::vector<std::string> lines;
    if (const auto to = rom_call(at)) {   // `call far F000:x`: no assembler writes one to a segment that is a number
        lines.push_back(std::format("        db   0{:02X}h", i.bytes[0]));
        lines.push_back(std::format("        dw   {}, 0{:04X}h", label(*to), endian::le16(i.bytes, 3)));
        lines[0] = left(lines[0], 44) + std::format(" ; {} 0{:04X}h:{}", i.bytes[0] == 0x9A ? "call far" : "jmp far", endian::le16(i.bytes, 3), label(*to));
        return lines;
    }
    if (prefixed_jump(i) && i.bytes.size() == 3 && i.bytes[0] == 0x67) {
        lines.push_back(left(std::format("        db   0{:02X}h", i.bytes[0]), 44) + " ; the next one counts with ECX");
        lines.push_back("        " + left(i.mnemonic, 6) + " " + label(*i.target));
        return lines;
    }
    std::vector<std::uint8_t> run;
    const auto flush = [&] {
        if (run.empty()) return;
        std::string line = "        db   ";
        for (std::size_t k = 0; k < run.size(); ++k) line += (k != 0 ? ", " : "") + std::format("0{:02X}h", run[k]);
        lines.push_back(std::move(line));
        run.clear();
    };
    std::size_t x = at;
    while (x < at + i.bytes.size()) {
        if (relocated_.contains(static_cast<std::uint32_t>(x))) {
            flush();
            lines.push_back("        dw   " + segment_at(static_cast<std::uint32_t>(x)));
            x += 2;
        } else {
            run.push_back(i.bytes[x - at]);
            ++x;
        }
    }
    flush();
    std::string text_form = mnemonic(at).value_or(std::string(text::trim(i.mnemonic + " " + i.operands)));
    if (i.wide) text_form = "32-bit: " + left(i.mnemonic, 6) + " " + (i.target ? label(*i.target) : build::assembly::operands(i.operands));
    if (!lines.empty()) lines[0] = left(lines[0], 44) + " ; " + std::string(text::rtrim(text_form));
    return lines;
}

Source DosImage::source(const std::set<std::uint32_t>* good) const {
    const std::string& name = name_;
    translate::l2::Assembly out({"; " + name + " -- reconstructed from the program image by CodeBreaker.", ";",
                                 "; One segment for each segment the program names. A word holding a segment is written as",
                                 "; that segment, so the program can be loaded anywhere; offsets inside a segment are the",
                                 "; original's numbers. Labels are L_<position in the load module>. Instructions written as",
                                 "; bytes are ones the assembler would encode differently; their mnemonic is in the comment.", "", ".386p", ""},
                                "masm", name);
    if (notes_) {
        out.append("; The code is a ROM's, which runs at one address: labels are L_<offset in its segment>, and the names below are the");
        out.append("; I/O ports it works with and the BIOS's variables in segment 40h.");
        out.extend(notes_->equates());
        out.append("");
    }
    Counts counts;
    const std::size_t size = image_.size();
    std::size_t done = 0;   // how far the segments before have got
    for (std::size_t k = 0; k < segments_.size(); ++k) {
        const std::size_t s = segments_[k];
        const std::size_t lo = s * 16;
        const std::size_t hi = k + 1 < segments_.size() ? static_cast<std::size_t>(segments_[k + 1]) * 16 : size;
        // The original's linker packed segments end to end, so the last instruction of one may run a few bytes into the paragraph
        // the next is named by. That next segment then starts where the one before stopped (byte-aligned), and its offsets count
        // from its paragraph all the same.
        const std::size_t over = std::max(done, lo) - lo;
        out.part(std::format("S{:04X}", s), "segment", std::nullopt, hi - lo);
        const char* align = over != 0 ? "byte" : "para";
        if (stack_in_ && s == *stack_in_ && hi == size) out.append(std::format("S{:04X} segment {} stack use16 'STACK'", s, align));
        else out.append(std::format("S{:04X} segment {} public use16 'C{:04X}'", s, align, s));
        out.append(std::format("        assume cs:S{:04X}, ds:nothing, es:nothing, ss:nothing", s));
        if (origin_ != 0 && s == 0) out.append(std::format("        org  {}", origin_));
        // (the segment by name, for the program's C: `FP_SEG(&codebreaker_seg_18e9)` is this segment wherever a build links
        // it -- the C does not write the original's segment numbers, which move when the C's own code is linked in)
        out.append(std::format("        public _codebreaker_seg_{:04x}", s));
        out.append(std::format("_codebreaker_seg_{:04x} label byte", s));
        std::size_t at = std::max(lo + over, s == 0 ? static_cast<std::size_t>(origin_) : std::size_t{0});   // (DOS supplies what is before a .COM file's origin)
        std::vector<std::uint8_t> run;
        const auto flush = [&] {
            // (a ROM's empty space: a long stretch of one byte is written as that)
            constexpr std::size_t kLong = 64;
            for (std::size_t from = 0, k = 0; notes_ && k < run.size();) {
                std::size_t e = k + 1;
                while (e < run.size() && run[e] == run[k]) ++e;
                if (e - k >= kLong) {
                    out.extend(build::assembly::data_lines({run.begin() + static_cast<std::ptrdiff_t>(from), run.begin() + static_cast<std::ptrdiff_t>(k)}));
                    out.append(std::format("        db   {} dup (0{:02X}h)", e - k, run[k]));
                    from = e;
                }
                k = e;
                if (k == run.size()) run.erase(run.begin(), run.begin() + static_cast<std::ptrdiff_t>(from));
            }
            const std::vector<std::string> lines = build::assembly::data_lines(run);
            out.extend(lines);
            run.clear();
        };
        while (at < hi) {
            const std::uint32_t here = static_cast<std::uint32_t>(at);
            if (labels_.contains(here)) {
                flush();
                if (notes_ && here >= rom_start_ && !ins_.contains(here)) {
                    out.append(left(label(here), 28) + " label byte");
                } else {
                    if (notes_ && here >= rom_start_ && analysis_.functions.contains(here + program_.base)) {
                        out.append("");
                        const rom_notes::Routine* r = notes_->routine(rom_offset(here));
                        if (r != nullptr && !r->about.empty()) out.extend(said_in_lines(r->about));
                    }
                    out.append(label(here) + ":");
                }
            }
            if (const auto i = ins_.find(here); i != ins_.end()) {
                flush();
                std::optional<std::string> written;
                if (good == nullptr || good->contains(here)) written = mnemonic(here);
                ++counts.instructions;
                if (!written) {
                    ++counts.raw;
                    const std::vector<std::string> lines = raw_lines(here);
                    out.extend(lines);
                } else {
                    std::string said;
                    if (const auto note = calls_.find(here); note != calls_.end()) said = note->second;
                    if (notes_ && here >= rom_start_) {
                        written = notes_->text(rom_offset(here), *written);
                        if (const std::string note = notes_->comment(rom_offset(here)); !note.empty()) said = said.empty() ? note : note + "  (" + said + ")";
                    }
                    out.append("        " + *written + (!said.empty() ? "    ; " + said : std::string()));
                }
                at += i->second.bytes.size();
            } else if (relocated_.contains(here)) {
                flush();
                out.append("        dw   " + segment_at(here));
                at += 2;
            } else if (tables_.contains(here)) {
                flush();
                const std::uint32_t base = code_segment(here);
                out.append("        dw   " + label(base + endian::le16(image_, here)) + rom_notes::less_base(rom_offset(base)));
                counts.data += 2;
                at += 2;
            } else {
                run.push_back(image_[at]);
                ++counts.data;
                ++at;
            }
        }
        flush();
        done = at;
        if (labels_.contains(static_cast<std::uint32_t>(hi)) && hi == size) out.append(label(static_cast<std::uint32_t>(hi)) + ":");
        // (the stack's room behind the file's bytes is not written: a linker puts it in the file as zeros; it is memory the header
        // asks for -- the stack is set there after linking)
        out.append(std::format("S{:04X} ends", s));
        out.append("");
    }
    out.part("end", "end");
    if (!flat_) {
        const std::uint32_t stack = (program_.ss - program_.load_segment) & 0xFFFF;
        if (stack >= top_) {   // the stack lies behind the load module
            if (stack > top_) {
                out.append("GAP segment para public use16 'GAP'");
                out.append(std::format("        db   {} dup (?)", (stack - top_) * 16));
                out.append("GAP ends");
            }
            out.append("STK segment para stack use16 'STACK'");
            out.append(std::format("        db   {} dup (?)", program_.sp));
            out.append("STK ends");
            out.append("");
        }
        // (an entry point outside the load module -- COMMAND.COM's is in its program prefix -- has no label to name; it is set in
        // the file's header after linking)
        out.append(entry_ && *entry_ < size ? "end " + label(*entry_) : "end");
    } else if (program_.kind == dos::Kind::Com && labels_.contains(origin_)) {
        out.append("end " + label(origin_));   // where it starts: the linker leaves out what is before
    } else {
        out.append("end");
    }
    return {text::join(out.lines(), "\n") + "\n", counts};
}

// ---- what the probing and the culprit search are given --------------------------------------------------------------------------

std::vector<build::assembly::Piece<std::uint32_t>> DosImage::pieces(const std::set<std::uint32_t>& good) const {
    std::vector<build::assembly::Piece<std::uint32_t>> out;
    std::size_t at = origin_, start = origin_;
    const std::size_t n = image_.size();
    const auto data = [&](std::size_t end) {
        if (end > start) out.push_back({start - origin_, end - start, std::nullopt, std::nullopt, false});
    };
    while (at < n) {
        const std::uint32_t here = static_cast<std::uint32_t>(at);
        if (const auto i = ins_.find(here); i != ins_.end()) {
            const std::size_t size = i->second.bytes.size();
            data(at);
            std::optional<Bytes> mask;
            if (i->second.where) {
                mask = Bytes(size, 0);
                (*mask)[*i->second.where - at] = 1;
                (*mask)[*i->second.where - at + 1] = 1;
            }
            out.push_back({at - origin_, size, mask, good.contains(here) ? std::optional<std::uint32_t>(here) : std::nullopt, i->second.target.has_value()});
            at += size;
            start = at;
        } else if (relocated_.contains(here)) {
            data(at);
            out.push_back({at - origin_, 2, Bytes{1, 1}, std::nullopt, false});
            at += 2;
            start = at;
        } else {
            ++at;
        }
    }
    data(n);
    return out;
}

std::map<std::uint32_t, build::assembly::Candidate> DosImage::candidates() const {
    std::map<std::uint32_t, build::assembly::Candidate> out;
    for (const auto& [at, i] : ins_) {
        if (i.target) continue;
        const std::optional<std::string> text_form = mnemonic(at);
        if (!text_form) continue;
        Bytes mask(i.bytes.size(), 0);
        if (i.where) {
            mask[*i.where - at] = 1;
            mask[*i.where - at + 1] = 1;
        }
        Bytes outside;
        for (std::size_t k = 0; k < i.bytes.size(); ++k)
            if (mask[k] == 0) outside.push_back(i.bytes[k]);
        out[at] = build::assembly::Candidate{*text_form, std::move(outside), std::move(mask)};
    }
    return out;
}

std::vector<std::string> DosImage::link_lines(std::string_view object) const {
    const std::string file = "file " + std::string(object);
    if (program_.kind == dos::Kind::Com) return {"format dos com", "option quiet, nodefaultlibs", file};
    if (flat_) return {"format raw bin", "option quiet, nodefaultlibs", file};
    // the stack's size is said outright: the linker would give a small one 4096 bytes
    const std::string stack = program_.sp != 0 ? std::format(", stack={}", program_.sp) : std::string();
    return {"format dos", "option quiet, nodefaultlibs, packcode=0, packdata=0" + stack, file};
}

}  // namespace cb::source::dos_image
