// source/rom_notes.cpp -- see rom_notes.hpp.
#include "source/rom_notes.hpp"

#include <algorithm>
#include <format>

#include "core/bytes_read.hpp"
#include "core/regex.hpp"
#include "core/text.hpp"
#include "knowledge/package.hpp"
#include "knowledge/reads.hpp"

namespace cb::source::rom_notes {

namespace {

constexpr std::uint32_t kBiosData = 0x40, kOwnSegment = 0x20000, kExtendedData = 0x10000;   // (the last two: no number a word can be)
constexpr std::uint32_t kEbdaPointer = 0x0E, kVectorTable = 0xFEF3, kFirstVector = 8, kVectorCount = 24;

const Regex& constant_place() {   // a place by its number alone: `word ptr ds:[013h]`, as the source writes it
    static const Regex r(R"(\b(ds|es|cs|ss|fs|gs):\[([0-9][0-9A-F]*)(h?)\])");
    return r;
}
const Regex& indexed_rom() {       // a table in the ROM: `cs:[di - 064A1h]`, `cs:[bx + 0D4BFh]`
    static const Regex r(R"(\bcs:\[((?:\w+ \+ )?\w+) ([+-]) ([0-9][0-9A-F]*)(h?)\])");
    return r;
}

std::uint32_t number(std::string_view digits, std::string_view h) { return text::parse_int<std::uint32_t>(digits, h.empty() ? 10 : 16).value_or(0); }

// An operand as the decoder writes it, when it is a number.
std::optional<std::uint32_t> immediate(std::string_view s) {
    if (s.empty() || s[0] < '0' || s[0] > '9') return std::nullopt;
    const bool hex = s.starts_with("0x");
    return text::parse_int<std::uint32_t>(hex ? s.substr(2) : s, hex ? 16 : 10);
}

std::vector<std::string_view> split_operands(std::string_view s) {
    std::vector<std::string_view> out;
    while (!s.empty()) {
        const std::size_t comma = s.find(',');
        out.push_back(text::trim(s.substr(0, comma)));
        s = comma == std::string_view::npos ? std::string_view() : s.substr(comma + 1);
    }
    return out;
}

std::string text_field(const knowledge::Value& v, std::string_view key) {
    const knowledge::Value* field = v.get(key);
    const std::string* t = field != nullptr ? field->text() : nullptr;
    return t != nullptr ? *t : std::string();
}

std::vector<std::uint32_t> offsets(const knowledge::Value& v, std::string_view key) {   // "0 2BDC 54F5"
    std::vector<std::uint32_t> out;
    const std::string field = text_field(v, key);
    for (const std::string_view at : text::split(field, ' '))
        if (const auto n = text::parse_int<std::uint32_t>(at, 16)) out.push_back(*n);
    return out;
}

std::map<std::uint32_t, std::string> text_places(const knowledge::Value& v, std::string_view key) {
    std::map<std::uint32_t, std::string> out;
    const knowledge::Value* field = v.get(key);
    if (field == nullptr || field->map() == nullptr) return out;
    for (const auto& [at, said] : *field->map())
        if (const auto place = text::parse_int<std::uint32_t>(at, 16); place && said.text() != nullptr) out[*place] = *said.text();
    return out;
}

}  // namespace

const RomNames& RomNames::standard() {
    static const RomNames names = [] {
        RomNames n;
        knowledge::Knowledge& kb = knowledge::standard();
        n.ports = kb.hardware_names("pc", "ports");
        n.cmos = kb.hardware_names("pc", "cmos");
        n.handlers = kb.table_names("pc", "handlers");
        n.places = kb.table_names("pc", "rom");
        n.drive_record = kb.table_names("pc", "drive_record");
        for (const knowledge::HardwareRegister& r : kb.hardware_registers("pc", "bios_data")) n.variables[r.address] = {r.name, static_cast<std::uint32_t>(r.width)};
        for (const auto& [id, entry] : kb.entries("pc", "routines")) {
            Routine r;
            r.name = text_field(entry, "name");
            r.about = text_field(entry, "doc");
            r.al = text_field(entry, "al"), r.ah = text_field(entry, "ah"), r.bx = text_field(entry, "bx"), r.text = text_field(entry, "text");
            r.size = text::parse_int<std::uint32_t>(text_field(entry, "size"), 16).value_or(0);
            r.labels = text_places(entry, "labels");
            r.notes = text_places(entry, "notes");
            r.data = text_places(entry, "data");
            r.calls = text_field(entry, "calls");
            r.place = !text_field(entry, "place").empty();
            n.routines.emplace(text_field(entry, "digest"), std::move(r));
        }
        for (const auto& [id, entry] : kb.entries("pc", "roms")) {
            KnownRom& rom = n.roms[text_field(entry, "digest")];
            rom.places = text_places(entry, "places");
            rom.about = text_places(entry, "about");
            rom.segments = offsets(entry, "segments");
            rom.starts = offsets(entry, "starts"), rom.starts32 = offsets(entry, "starts32"), rom.data = offsets(entry, "data");
            const knowledge::Value* memory = entry.get("memory");   // {"ds 2C00-4FFF": {"0072": "undi_irq_line", ...}, ...}
            if (memory != nullptr && memory->map() != nullptr)
                for (const auto& [where, held] : *memory->map()) {
                    KnownRom::Memory m{.segment = where.substr(0, 2), .names = text_places(*memory, where)};
                    if (where.size() == 12) {
                        m.from = text::parse_int<std::uint32_t>(where.substr(3, 4), 16).value_or(0);
                        m.to = text::parse_int<std::uint32_t>(where.substr(8, 4), 16).value_or(0);
                    }
                    rom.memory.push_back(std::move(m));
                }
        }
        return n;
    }();
    knowledge::record_kind("pc", "registers");
    knowledge::record_kind("pc", "roms");
    knowledge::record_kind("pc", "routines");
    return names;
}

std::string less_base(std::uint32_t base) {
    if (base == 0) return {};
    return base < 0x8000 ? std::format(" - 0{:04X}h", base) : std::format(" + 0{:04X}h", 0x10000 - base);   // (no assembler takes off more than 7FFFh)
}

std::uint32_t KnownRom::segment_of(std::uint32_t at) const {
    const auto next = std::ranges::upper_bound(segments, at);
    return next != segments.begin() ? *std::prev(next) : 0;
}

std::optional<std::uint32_t> rom_place(const Insn& insn) {
    static const Regex place(R"(cs:\[(?:(?:\w+ \+ )?\w+ ([+-]) )?(0x[0-9a-f]+|\d+)\])");
    const auto m = place.search(insn.operands);
    if (!m) return std::nullopt;
    const std::uint32_t to = immediate((*m)[2]).value_or(0);
    if (!(*m)[1].empty() && to < 0x80) return std::nullopt;   // (a field of what the register points at: `cs:[bp + 4]`)
    return (*m)[1] == "-" ? (0x10000 - to) & 0xFFFF : to;
}

std::string rom_digest(ByteView rom) {
    std::uint64_t hash = 0xCBF29CE484222325u;
    for (const std::uint8_t b : rom) hash = (hash ^ b) * 0x100000001B3u;
    return std::format("{:016x}", hash);
}

// ---- routines by their bytes -----------------------------------------------------------------------------------------------

std::vector<std::pair<std::uint32_t, std::string>> routine_digests(const std::map<std::uint32_t, Insn>& code, std::uint32_t start, std::uint32_t limit) {
    std::vector<std::pair<std::uint32_t, std::string>> out;
    std::uint64_t hash = 0xCBF29CE484222325u;   // FNV-1a
    const auto add = [&hash](std::uint32_t b) { hash = (hash ^ (b & 0xFF)) * 0x100000001B3u; };
    std::uint32_t at = start;
    for (auto i = code.find(start); i != code.end() && i->first == at && at - start < limit; ++i) {
        const Insn& insn = i->second;
        std::size_t said = insn.bytes.size();
        // (a near distance of 16 bits is the last two bytes, and so is a place in the ROM by its number)
        if (said > 2 && (insn.target || insn.operands.find("cs:[") != std::string::npos)) said -= 2;
        for (std::size_t k = 0; k < said; ++k) add(insn.bytes[k]);
        for (std::size_t k = said; k < insn.bytes.size(); ++k) add(0);
        at += static_cast<std::uint32_t>(insn.bytes.size());
        out.emplace_back(at - start, std::format("{:016x}", hash));
    }
    return out;
}

// ---- what the registers hold ----------------------------------------------------------------------------------------------

std::optional<std::pair<RomNotes::Reg, int>> RomNotes::reg_of(std::string_view name) {
    static const std::map<std::string_view, std::pair<Reg, int>> regs = {
        {"ax", {Ax, 0}}, {"bx", {Bx, 0}}, {"cx", {Cx, 0}}, {"dx", {Dx, 0}}, {"si", {Si, 0}}, {"di", {Di, 0}}, {"bp", {Bp, 0}},
        {"ds", {Ds, 0}}, {"es", {Es, 0}}, {"al", {Ax, 1}}, {"ah", {Ax, 2}}, {"bl", {Bx, 1}}, {"bh", {Bx, 2}}, {"cl", {Cx, 1}},
        {"ch", {Cx, 2}}, {"dl", {Dx, 1}}, {"dh", {Dx, 2}},
        {"eax", {Ax, 0}}, {"ebx", {Bx, 0}}, {"ecx", {Cx, 0}}, {"edx", {Dx, 0}}, {"esi", {Si, 0}}, {"edi", {Di, 0}}, {"ebp", {Bp, 0}}};
    const auto it = regs.find(name);
    return it != regs.end() ? std::optional(it->second) : std::nullopt;
}

RomNotes::Word RomNotes::State::word(Reg r) const {
    if (r == Ds || r == Es) return low[r];
    return low[r] && high[r] ? Word(*low[r] | *high[r] << 8) : std::nullopt;
}

void RomNotes::State::set(Reg r, Word value) {
    if (r == Ds || r == Es) {
        low[r] = value;
        return;
    }
    const bool plain = value && *value < 0x10000;   // (a segment without a number is not followed through a general register)
    low[r] = plain ? Word(*value & 0xFF) : std::nullopt;
    high[r] = plain ? Word(*value >> 8) : std::nullopt;
}

bool RomNotes::State::meet(const State& other) {
    bool changed = false;
    const auto both = [&changed](Word& mine, const Word& theirs) {
        if (mine && mine != theirs) {
            mine.reset();
            changed = true;
        }
    };
    for (std::size_t r = 0; r < kRegs; ++r) both(low[r], other.low[r]), both(high[r], other.high[r]);
    if (stack.size() != other.stack.size()) {   // what is on both, from the top
        const std::size_t n = std::min(stack.size(), other.stack.size());
        if (stack.size() > n) {
            stack.erase(stack.begin(), stack.end() - static_cast<std::ptrdiff_t>(n));
            changed = true;
        }
    }
    for (std::size_t k = 0; k < stack.size(); ++k) both(stack[stack.size() - 1 - k], other.stack[other.stack.size() - 1 - k]);
    return changed;
}

// The word at a place whose content is known: in the ROM, or the variable that holds the extended data area's segment.
RomNotes::Word RomNotes::memory(std::string_view operand, const State& s) const {
    static const Regex place(R"(^word ptr (?:(cs|ds|es):)?\[(0x[0-9a-f]+|\d+)\]$)");
    const auto m = place.search(operand);
    if (!m) return std::nullopt;
    const std::uint32_t at = immediate((*m)[2]).value_or(0);
    if ((*m)[1] == "cs") return at + 2 <= rom_.size() ? Word(endian::le16(rom_, at)) : std::nullopt;
    const Word segment = s.word((*m)[1] == "es" ? Es : Ds);
    return segment == kBiosData && at == kEbdaPointer ? Word(kExtendedData) : std::nullopt;
}

void RomNotes::step(const Insn& i, State& s) const {
    const std::vector<std::string_view> o = split_operands(i.operands);
    const std::string_view m = i.mnemonic;
    const auto forget = [&s](std::string_view name) {
        if (const auto r = reg_of(name)) {
            if (r->second == 0) s.set(r->first, std::nullopt);
            else (r->second == 1 ? s.low : s.high)[r->first].reset();
        }
    };
    const auto value_of = [&](std::string_view operand) -> Word {
        if (const auto n = immediate(operand)) return *n & 0xFFFF;
        if (operand == "cs") return kOwnSegment;
        if (const auto r = reg_of(operand)) return r->second == 0 ? s.word(r->first) : (r->second == 1 ? s.low : s.high)[r->first];
        return memory(operand, s);
    };
    const auto assign = [&](std::string_view name, Word value) {
        const auto r = reg_of(name);
        if (!r) return;
        if (r->second == 0) s.set(r->first, value);
        else (r->second == 1 ? s.low : s.high)[r->first] = value ? Word(*value & 0xFF) : std::nullopt;
    };
    const auto pop = [&s]() -> Word {
        if (s.stack.empty()) return std::nullopt;
        const Word top = s.stack.back();
        s.stack.pop_back();
        return top;
    };
    if (m == "push" && o.size() == 1) {
        s.stack.push_back(value_of(o[0]));
        if (o[0].starts_with("e") && o[0].size() == 3) s.stack.push_back(std::nullopt);
    } else if (m == "pop" && o.size() == 1) {
        if (o[0].starts_with("e") && o[0].size() == 3) (void)pop();
        assign(o[0], pop());
    } else if (m == "pushf") {
        s.stack.push_back(std::nullopt);
    } else if (m == "popf") {
        (void)pop();
    } else if (m == "pushfd") {
        s.stack.insert(s.stack.end(), 2, std::nullopt);
    } else if (m == "popfd") {
        (void)pop(), (void)pop();
    } else if (m == "pusha" || m == "pushaw" || m == "pushal" || m == "pushad") {
        s.stack.insert(s.stack.end(), m == "pusha" || m == "pushaw" ? 8 : 16, std::nullopt);
    } else if (m == "popa" || m == "popaw" || m == "popal" || m == "popad") {
        for (int k = m == "popa" || m == "popaw" ? 8 : 16; k > 0; --k) (void)pop();
        for (const Reg r : {Ax, Bx, Cx, Dx, Si, Di, Bp}) s.set(r, std::nullopt);
    } else if (m == "mov" && o.size() == 2) {
        assign(o[0], value_of(o[1]));
    } else if ((m == "xor" || m == "sub") && o.size() == 2 && o[0] == o[1]) {
        assign(o[0], 0u);
    } else if ((m == "inc" || m == "dec" || m == "add" || m == "sub") && !o.empty()) {
        const Word before = value_of(o[0]), by = o.size() == 2 ? value_of(o[1]) : Word(1u);
        const bool up = m == "inc" || m == "add";
        assign(o[0], before && by && *before < 0x10000 && *by < 0x10000 ? Word((up ? *before + *by : *before - *by) & 0xFFFF) : std::nullopt);
        if (!o.empty() && o[0] == "sp") s.stack.clear();
    } else if (m == "xchg" && o.size() == 2) {
        const Word a = value_of(o[0]), b = value_of(o[1]);
        assign(o[0], b), assign(o[1], a);
    } else if (m == "lds" || m == "les") {
        if (!o.empty()) forget(o[0]);
        s.set(m == "lds" ? Ds : Es, std::nullopt);
    } else if (m == "cmp" || m == "test" || m == "out" || m == "bt" || m == "nop" || m == "cli" || m == "sti" || m == "cld" || m == "std" || m == "clc" ||
               m == "stc" || m == "cmc" || m.starts_with("j")) {
        // nothing a register holds changes
    } else if (m == "leave" || m == "enter") {
        s.stack.clear();
        s.set(Bp, std::nullopt);
    } else if (m == "call" || m == "lcall" || m == "int") {
        for (const Reg r : {Ax, Bx, Cx, Dx, Si, Di, Bp}) s.set(r, std::nullopt);
        if (!s.stack.empty() && s.stack.back() == kOwnSegment) s.stack.pop_back();   // `push cs / call near`: a far routine takes it
    } else if (m.starts_with("loop")) {
        s.set(Cx, std::nullopt);
    } else if (!o.empty() && reg_of(o[0]) && m != "mul" && m != "imul" && m != "div" && m != "idiv" && !m.starts_with("rep")) {
        forget(o[0]);
        if (o[0] == "sp") s.stack.clear();
    } else if (!o.empty() && m != "mul" && m != "imul" && m != "div" && m != "idiv" && !m.starts_with("rep") && o[0].find("ptr") != std::string_view::npos &&
               !m.starts_with("lods") && !m.starts_with("scas") && !m.starts_with("movs") && !m.starts_with("stos")) {
        // it writes memory
    } else {
        for (const Reg r : {Ax, Bx, Cx, Dx, Si, Di}) s.set(r, std::nullopt);
    }
}

void RomNotes::follow(const std::map<std::uint32_t, Insn>& code, std::set<std::uint32_t> starts, const std::map<std::uint32_t, std::vector<std::uint32_t>>& tables) {
    // what a jump through a table leads to starts with what the registers hold at the jump
    std::map<std::uint32_t, const std::vector<std::uint32_t>*> through;
    std::set<std::uint32_t> taken;
    for (const auto& [at, i] : code)
        if (!i.target && (i.mnemonic == "jmp" || i.mnemonic == "call"))
            if (const auto place = rom_place(i))
                if (const auto t = tables.find(segment_of(at) + *place); t != tables.end()) through[at] = &t->second, taken.insert(t->first);
    for (const auto& [at, places] : tables)
        if (!taken.contains(at)) starts.insert(places.begin(), places.end());
    std::set<std::uint32_t> work;
    const auto reach = [&](std::uint32_t at, const State& s) {
        if (!code.contains(at)) return;
        const auto [it, first] = before_.try_emplace(at, s);
        if (first || it->second.meet(s)) work.insert(at);
    };
    for (const std::uint32_t at : starts) reach(at, State{});
    while (!work.empty()) {
        const std::uint32_t at = *work.begin();
        work.erase(work.begin());
        const Insn& i = code.at(at);
        State s = before_.at(at);
        const std::string_view m = i.mnemonic;
        const bool call = m == "call" || m == "lcall";
        if (i.target) {
            State there = s;
            if (call) there.stack.clear();
            if (m.starts_with("loop")) there.set(Cx, std::nullopt);
            reach(*i.target, there);
        }
        if (const auto t = through.find(at); t != through.end()) {
            State there = s;
            if (call) there.stack.clear();
            for (const std::uint32_t to : *t->second) reach(to, there);
        }
        if (m == "jmp" || m == "ljmp" || m.starts_with("ret") || m.starts_with("iret") || m == "hlt") continue;
        step(i, s);
        if (s.stack.size() > 64) s.stack.erase(s.stack.begin(), s.stack.end() - 64);
        reach(at + static_cast<std::uint32_t>(i.bytes.size()), s);
    }
}

// ---- names -------------------------------------------------------------------------------------------------------------------

RomNotes::RomNotes(const std::map<std::uint32_t, Insn>& code, const std::set<std::uint32_t>& starts, const std::set<std::uint32_t>& functions, ByteView rom,
                   const RomNames& names, bool system_rom, const std::map<std::uint32_t, std::vector<std::uint32_t>>& tables)
    : known_(names), rom_(rom.begin(), rom.end()), functions_(functions) {
    if (!known_.roms.empty())
        if (const auto r = known_.roms.find(rom_digest(rom_)); r != known_.roms.end()) whole_ = &r->second;
    follow(code, starts, tables);
    std::set<std::string> used;
    const auto name = [&](std::uint32_t at, const std::string& said) {   // (a name is one place's)
        if (said.empty() || names_.contains(at)) return;
        names_[at] = used.insert(said).second ? said : std::format("{}_{:04X}", said, at);
        used.insert(names_[at]);
    };
    if (whole_ != nullptr)
        for (const auto& [at, said] : whole_->places) name(at, said);
    // the routines known by their bytes, the longest that fits
    std::uint32_t longest = 0;
    for (const auto& [digest, r] : known_.routines) longest = std::max(longest, r.size);
    std::map<std::uint32_t, std::vector<const Routine*>> fits;   // the longest last
    std::set<std::uint32_t> places = functions;
    if (!known_.routines.empty()) {
        places.insert(starts.begin(), starts.end());
        for (const auto& [at, to] : tables) places.insert(to.begin(), to.end());
        for (const auto& [at, i] : code)
            if (i.target) places.insert(*i.target);
    }
    for (const std::uint32_t at : places)
        for (const auto& [size, digest] : routine_digests(code, at, longest))
            for (auto [r, last] = known_.routines.equal_range(digest); r != last; ++r)
                if (r->second.size == size && (r->second.place || functions.contains(at))) fits[at].push_back(&r->second);
    const auto goes_to = [&](std::uint32_t at, std::uint32_t size) -> std::string {
        for (auto i = code.lower_bound(at); i != code.end() && i->first < at + size; ++i)
            if (i->second.target && (*i->second.target < at || *i->second.target >= at + size)) {
                const auto r = routines_.find(*i->second.target);
                return r != routines_.end() ? r->second->name : std::string();
            }
        return {};
    };
    for (bool again = true; again;) {   // (what passes on to another is known once that one is)
        again = false;
        for (const auto& [at, all] : fits) {
            if (routines_.contains(at)) continue;
            for (auto r = all.rbegin(); r != all.rend(); ++r)
                if ((*r)->calls.empty() || (*r)->calls == goes_to(at, (*r)->size)) {
                    routines_[at] = *r;
                    again = true;
                    break;
                }
        }
    }
    if (whole_ != nullptr)
        for (const auto& [at, about] : whole_->about) {
            if (const auto r = routines_.find(at); r != routines_.end()) own_[at] = *r->second;
            own_[at].about = about;
        }
    drives_ = std::ranges::any_of(routines_, [](const auto& r) { return r.second->name.starts_with("hdd_"); });
    for (const bool whole : {true, false})   // (a routine's own name before those of the places inside another)
        for (const auto& [at, r] : routines_) {
            if (whole) name(at, r->name);
            else for (const auto& [in, said] : r->labels) name(at + in, said);
            for (const auto& [in, said] : r->notes) comments_[at + in] = said;
        }
    if (system_rom && rom_.size() == 0x10000) {
        for (std::uint32_t k = 0; k < kVectorCount; ++k)
            if (const auto h = known_.handlers.find(k + kFirstVector); h != known_.handlers.end()) {
                const std::uint32_t at = endian::le16(rom_, kVectorTable + 2 * k);
                if (at != 0 && !known_.places.contains(at)) name(at, h->second);
            }
        for (const auto& [at, said] : known_.places) name(at, said);
    }
    for (const auto& [at, said] : std::map(names_)) {   // what the fixed places jump to are the routines themselves
        const auto i = code.find(at);
        constexpr std::string_view kEntry = "_fixed_entry";
        if (i != code.end() && i->second.mnemonic == "jmp" && i->second.target && said.ends_with(kEntry))
            name(*i->second.target, said.substr(0, said.size() - kEntry.size()));
    }
    // the texts given to the routines that show one: `push cs / push offset text / push cs / call`, `mov si, offset text / call`
    for (auto i = code.begin(); i != code.end(); ++i) {
        if (i->second.mnemonic != "call" || !i->second.target) continue;
        const Routine* shows = routine(*i->second.target);
        if (shows == nullptr || shows->text.empty()) continue;
        auto before = i;
        for (int back = 0; back < 4 && before != code.begin(); ++back) {
            --before;
            const Insn& b = before->second;
            const bool pushed = b.mnemonic == "push";
            const auto place = immediate(pushed ? std::string_view(b.operands) : b.operands.starts_with("si, ") ? std::string_view(b.operands).substr(4) : "");
            if (pushed && b.operands == "cs") continue;
            if (!place || pushed != (shows->text == "stack") || *place >= rom_.size()) break;
            const auto byte = rom_[*place];
            if (byte != 0x0D && byte != 0x0A && byte != 0x07 && (byte < 0x20 || byte > 0x7E)) break;
            texts_.insert(*place);
            name(*place, std::format("text_{:04X}", *place));
            if (pushed) pushed_texts_[before->first] = *place;
            std::string said;
            for (std::uint32_t k = *place; k < rom_.size() && rom_[k] != 0 && said.size() < 70; ++k)
                if (rom_[k] >= 0x20 && rom_[k] < 0x7F) said += static_cast<char>(rom_[k]);
            comments_[before->first] = std::format("\"{}\"", text::trim(said));
            break;
        }
    }
    std::set<std::uint32_t> inside;
    for (const auto& [at, i] : code)
        for (std::uint32_t k = 1; k < i.bytes.size(); ++k) inside.insert(at + k);
    for (const auto& [at, i] : code) {
        mnemonics_[at] = i.mnemonic;
        // four letters in one number, first letter in the highest byte: the mark of a step
        if (const std::size_t last = i.operands.rfind(' '); i.mnemonic == "push" || (i.mnemonic == "mov" && i.operands.starts_with("eax, "))) {
            const std::uint32_t n = immediate(std::string_view(i.operands).substr(last == std::string::npos ? 0 : last + 1)).value_or(0);
            std::string letters;
            for (int shift = 24; shift >= 0; shift -= 8) letters += static_cast<char>(n >> shift & 0xFF);
            if (std::ranges::all_of(letters, [](char c) { return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); }))
                comments_.try_emplace(at, std::format("'{}'", letters));
        }
        if (i.target && i.mnemonic == "call") calls_[at] = *i.target;
        // places in the ROM read as data
        if (const auto place = rom_place(i)) {
            const std::uint32_t to = segment_of(at) + *place;
            if (to < rom_.size() && !inside.contains(to)) {
                data_.insert(to);
                const auto owner = routines_.upper_bound(at);
                if (owner != routines_.begin()) {
                    const auto& [start, r] = *std::prev(owner);
                    if (const auto said = r->data.find(at - start); said != r->data.end()) name(to, said->second);
                }
                // a segment constant says what it is by being loaded as one
                if (i.mnemonic == "mov" && (i.operands.starts_with("ds,") || i.operands.starts_with("es,")) && i.operands.find(std::format("cs:[{:#x}]", *place)) != std::string::npos && to + 2 <= rom_.size()) {
                    const std::uint32_t segment = endian::le16(rom_, to);
                    name(to, segment == 0 ? "segment_0000_vectors" : segment == kBiosData ? "segment_0040_bios_data" : std::format("segment_{:04X}", segment));
                }
            }
        }
    }
}

const Routine* RomNotes::routine(std::uint32_t at) const {
    if (const auto own = own_.find(at); own != own_.end()) return &own->second;
    const auto it = routines_.find(at);
    return it != routines_.end() ? it->second : nullptr;
}

std::string RomNotes::variable(std::uint32_t offset) const {
    auto it = known_.variables.upper_bound(offset);
    if (it == known_.variables.begin()) return {};
    --it;
    const std::uint32_t in = offset - it->first;
    if (in >= it->second.width) return {};
    return in == 0 ? it->second.name : std::format("{} + {}", it->second.name, in);
}

std::string RomNotes::text(std::uint32_t at, const std::string& written) const {
    if (const auto p = pushed_texts_.find(at); p != pushed_texts_.end()) return "push   offset " + names_.at(p->second);
    const auto b = before_.find(at);
    static const State nothing;
    const State& s = b != before_.end() ? b->second : nothing;
    const auto label = [this](std::uint32_t place) {
        const auto n = names_.find(place);
        return n != names_.end() ? n->second : std::format("{}_{:04X}", functions_.contains(place) ? "sub" : before_.contains(place) ? "L" : "D", place);
    };
    const std::uint32_t base = segment_of(at);
    const auto in_segment = [&](std::uint32_t place) { return label(place) + less_base(base); };
    std::string out = constant_place().replace_all(written, [&](const RegexMatch& m) {
        const std::uint32_t place = number(m[2], m[3]);
        if (m[1] == "cs") return data_.contains(base + place) ? std::format("cs:[{}]", in_segment(base + place)) : std::string(m.whole());
        if (m[1] == "ss") return std::string(m.whole());
        const auto of_this_rom = [&]() -> std::string {
            if (whole_ == nullptr) return std::string(m.whole());
            for (const KnownRom::Memory& part : whole_->memory)
                if (part.segment == m[1] && at >= part.from && at <= part.to)
                    if (const auto said = part.names.find(place); said != part.names.end()) return std::format("{}:[{}]", m[1], said->second);
            return std::string(m.whole());
        };
        if (m[1] == "fs" || m[1] == "gs") return of_this_rom();
        const Word segment = s.word(m[1] == "ds" ? Ds : Es);
        if (segment == kExtendedData) return std::format("{}:[ebda + 0{:02X}h]", m[1], place);
        if (segment == 0u && place < 0x400) return std::format("{}:[4 * 0{:02X}h{}]", m[1], place / 4, place % 4 != 0 ? std::format(" + {}", place % 4) : "");
        const std::string name = segment == kBiosData ? variable(place) : std::string();
        if (name.empty() && segment != kBiosData && segment != 0u) return of_this_rom();
        return name.empty() ? std::string(m.whole()) : std::format("{}:[{}]", m[1], name);
    });
    out = indexed_rom().replace_all(out, [&](const RegexMatch& m) {
        const std::uint32_t n = number(m[3], m[4]);
        if (n < 0x80) {
            const auto field = known_.drive_record.find(n);
            return m[1] == "bp" && m[2] == "+" && drives_ && field != known_.drive_record.end() ? std::format("cs:[bp + {}]", field->second) : std::string(m.whole());
        }
        const std::uint32_t place = m[2] == "-" ? (0x10000 - n) & 0xFFFF : n;
        return data_.contains(base + place) ? std::format("cs:[{} + {}]", m[1], in_segment(base + place)) : std::string(m.whole());
    });
    static const Regex port(R"(^(out\s+|in\s+\w+, )([0-9][0-9A-F]*)(h?)(,.*)?$)");
    if (const auto m = port.search(out))
        if (const auto p = known_.ports.find(number((*m)[2], (*m)[3])); p != known_.ports.end())
            out = std::string((*m)[1]) + "port_" + p->second + std::string((*m)[4]);
    return out;
}

std::string RomNotes::comment(std::uint32_t at) const {
    if (const auto said = comments_.find(at); said != comments_.end()) return said->second;
    const auto b = before_.find(at);
    const auto m = mnemonics_.find(at);
    if (b == before_.end() || m == mnemonics_.end()) return {};
    const State& s = b->second;
    const auto cmos = [this](const Word& index) -> std::string {
        if (!index) return {};
        const auto n = known_.cmos.find(*index & 0x7F);
        return n != known_.cmos.end() ? "CMOS " + n->second : std::format("CMOS {:02X}h", *index & 0x7F);
    };
    if (const auto c = calls_.find(at); c != calls_.end()) {
        const Routine* r = routine(c->second);
        if (r == nullptr) return {};
        if (r->al == "cmos") return cmos(s.low[Ax]);
        if (r->ah == "cmos") return cmos(s.high[Ax]);
        if (const Word field = s.word(Bx); r->bx == "setting" && field) {
            const std::uint32_t low = *field & 7, high = low + (*field >> 3 & 7);
            const std::string bits = high == low ? std::format("bit {}", low) : std::format("bits {}-{}", low, high);
            return (*field & 0x80 ? std::format("second CMOS bank {:02X}h", *field >> 8) : cmos(*field >> 8)) + ", " + bits;
        }
        return {};
    }
    if (m->second == "in" || m->second == "out") {
        const auto d = s.word(Dx);
        const auto p = d ? known_.ports.find(*d) : known_.ports.end();
        return p != known_.ports.end() ? p->second : std::string();
    }
    return {};
}

std::vector<std::string> RomNotes::equates() const {
    std::vector<std::string> out;
    for (const auto& [at, p] : known_.ports)
        if (at < 0x100) out.push_back(std::format("{:<28} equ 0{:02X}h", "port_" + p, at));
    out.push_back(std::format("{:<28} equ 0       ; the extended BIOS data area, in the segment 0040:[ebda_segment] holds", "ebda"));
    for (const auto& [at, v] : known_.variables) out.push_back(std::format("{:<28} equ 0{:02X}h", v.name, at));
    if (whole_ != nullptr) {
        std::set<std::string> said;
        for (const KnownRom::Memory& part : whole_->memory)
            for (const auto& [at, name] : part.names)
                if (said.insert(name).second) out.push_back(std::format("{:<28} equ 0{:02X}h{}", name, at, said.size() == 1 ? "     ; what this ROM keeps in memory" : ""));
    }
    if (drives_)
        for (const auto& [at, name] : known_.drive_record) out.push_back(std::format("{:<28} equ 0{:02X}h{}", name, at, at == known_.drive_record.begin()->first ? "     ; the fields of a drive's record, which CS:BP points at" : ""));
    return out;
}

}  // namespace cb::source::rom_notes
