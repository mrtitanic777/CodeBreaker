// cb-unity: alone
#include "build/compare/program_run16.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <utility>

#include "build/compare/machine16.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/text.hpp"

namespace cb::build::compare {

namespace unicorn = emu::unicorn;

namespace {

constexpr std::uint32_t kLowest = 0x0800, kTop = 0xE000;   // the paragraphs programs may have
constexpr unsigned kGateInterrupt = 0xFE;
constexpr Far kNoHandler{0xF800, 0};                       // what an interrupt vector holds that the program has not set
constexpr std::uint16_t kCarry = 1;

int unicorn_register(Machine16::Register r) {
    constexpr int kIds[] = {UC_X86_REG_AX, UC_X86_REG_BX, UC_X86_REG_CX, UC_X86_REG_DX, UC_X86_REG_SI, UC_X86_REG_DI, UC_X86_REG_BP,
                            UC_X86_REG_SP, UC_X86_REG_CS, UC_X86_REG_DS, UC_X86_REG_ES, UC_X86_REG_SS, UC_X86_REG_IP, UC_X86_REG_FLAGS};
    return kIds[r];
}

std::uint16_t word_in(const Bytes& b, std::size_t at) { return at + 2 > b.size() ? std::uint16_t{0} : static_cast<std::uint16_t>(b[at] | b[at + 1] << 8); }

// Does NAME fit PATTERN with * and ? (of names in capitals)?
bool fits(std::string_view name, std::string_view pattern) {
    if (pattern == "*.*") pattern = "*";
    if (pattern.empty()) return name.empty();
    if (pattern[0] == '*') return fits(name, pattern.substr(1)) || (!name.empty() && fits(name.substr(1), pattern));
    return !name.empty() && (pattern[0] == '?' || pattern[0] == name[0]) && fits(name.substr(1), pattern.substr(1));
}

}  // namespace

Machine16::Machine16(std::filesystem::path in, std::size_t most, Coprocessor coprocessor) : has_coprocessor(coprocessor == Coprocessor::Present), folder(std::move(in)), handle_(UC_ARCH_X86, UC_MODE_16), left_(most) {
    const auto& uc = unicorn::api();
    unicorn::check(uc.uc_mem_map(handle_.get(), 0, 0x110000, UC_PROT_ALL), "uc_mem_map");
    if (!has_coprocessor) {
        std::uint64_t cr0 = 0x14;                                                // (EM: its instructions are interrupt 7)
        unicorn::check(uc.uc_reg_write(handle_.get(), UC_X86_REG_CR0, &cr0), "uc_reg_write");
    }
    if (has_coprocessor) set_coprocessor_control(0x37F);                         // (as after FNINIT)
    uc_hook hook = 0;
    // (a C function for the library: it only notes which interrupt it was, and what is done happens outside)
    const auto noted = +[](uc_engine* engine, std::uint32_t number, void* self) {
        static_cast<Machine16*>(self)->stopped_by_ = number;
        unicorn::api().uc_emu_stop(engine);
    };
    unicorn::check(uc.uc_hook_add(handle_.get(), &hook, UC_HOOK_INTR, reinterpret_cast<void*>(noted), this, 1, 0), "uc_hook_add");
    for (std::uint32_t i = 0; i < 256; ++i) {
        set_word(i * 4, kNoHandler.offset);
        set_word(i * 4 + 2, kNoHandler.segment);
    }
    set_byte(kNoHandler.linear(), 0xCF);   // (IRET)
    Bytes gates(0x10000 - 0x8000);
    for (std::size_t i = 0; i + 4 <= gates.size(); i += 4) {
        gates[i] = 0xCD;
        gates[i + 1] = kGateInterrupt;
    }
    write(kGates * 16u, gates);
    for (std::uint16_t i = 0; i < 5; ++i) files_[i] = std::make_shared<File>(File{.is_screen = true});
}

std::uint16_t Machine16::get(Register r) const {
    std::uint64_t v = 0;
    unicorn::check(unicorn::api().uc_reg_read(handle_.get(), unicorn_register(r), &v), "uc_reg_read");
    return static_cast<std::uint16_t>(v);
}
void Machine16::set(Register r, std::uint16_t v) {
    const std::uint64_t wide = v;
    unicorn::check(unicorn::api().uc_reg_write(handle_.get(), unicorn_register(r), &wide), "uc_reg_write");
}
std::uint16_t Machine16::coprocessor_control() const {
    std::uint64_t v = 0;
    unicorn::check(unicorn::api().uc_reg_read(handle_.get(), UC_X86_REG_FPCW, &v), "uc_reg_read");
    return static_cast<std::uint16_t>(v);
}
void Machine16::set_coprocessor_control(std::uint16_t v) {
    const std::uint64_t wide = v;
    unicorn::check(unicorn::api().uc_reg_write(handle_.get(), UC_X86_REG_FPCW, &wide), "uc_reg_write");
}
std::uint8_t Machine16::byte(std::uint32_t at) const {
    std::uint8_t v = 0;
    unicorn::check(unicorn::api().uc_mem_read(handle_.get(), at, &v, 1), "uc_mem_read");
    return v;
}
std::uint16_t Machine16::word(std::uint32_t at) const { return static_cast<std::uint16_t>(byte(at) | byte(at + 1) << 8); }
void Machine16::set_byte(std::uint32_t at, std::uint8_t v) { unicorn::check(unicorn::api().uc_mem_write(handle_.get(), at, &v, 1), "uc_mem_write"); }
void Machine16::set_word(std::uint32_t at, std::uint16_t v) {
    set_byte(at, static_cast<std::uint8_t>(v));
    set_byte(at + 1, static_cast<std::uint8_t>(v >> 8));
}
void Machine16::write(std::uint32_t at, const Bytes& data) {
    if (!data.empty()) unicorn::check(unicorn::api().uc_mem_write(handle_.get(), at, data.data(), data.size()), "uc_mem_write");
}
std::string Machine16::text(Far at, char last) const {
    std::string s;
    for (std::uint32_t i = 0; i < 0x10000; ++i) {
        const char c = static_cast<char>(byte(at.linear() + i));
        if (c == last) break;
        s += c;
    }
    return s;
}
void Machine16::set_text(Far at, std::string_view s) {
    Bytes b(s.begin(), s.end());
    b.push_back(0);
    write(at.linear(), b);
}
void Machine16::push(std::uint16_t v) {
    const auto sp = static_cast<std::uint16_t>(get(SP) - 2);
    set(SP, sp);
    set_word(get(SS) * 16u + sp, v);
}
std::uint16_t Machine16::pop() {
    const std::uint16_t sp = get(SP), v = word(get(SS) * 16u + sp);
    set(SP, static_cast<std::uint16_t>(sp + 2));
    return v;
}

std::uint16_t Machine16::take(std::uint32_t paragraphs) {
    std::uint32_t at = kLowest;
    for (const auto& [segment, size] : taken_) {
        if (segment - at >= paragraphs) break;
        at = segment + size;
    }
    if (paragraphs == 0 || at + paragraphs > kTop) return 0;
    taken_[static_cast<std::uint16_t>(at)] = paragraphs;
    return static_cast<std::uint16_t>(at);
}
void Machine16::give_back(std::uint16_t segment) { taken_.erase(segment); }
std::uint32_t Machine16::size_of(std::uint16_t segment) const {
    const auto it = taken_.find(segment);
    return it == taken_.end() ? 0 : it->second;
}
bool Machine16::resize(std::uint16_t segment, std::uint32_t paragraphs) {
    const auto it = taken_.find(segment);
    if (it == taken_.end()) return false;
    const auto next = std::next(it);
    if (segment + paragraphs > (next == taken_.end() ? kTop : next->first)) return false;
    it->second = paragraphs;
    return true;
}
std::uint32_t Machine16::most_free() const {
    std::uint32_t at = kLowest, most = 0;
    for (const auto& [segment, size] : taken_) {
        most = std::max(most, segment - at);
        at = segment + size;
    }
    return std::max(most, kTop - at);
}

void Machine16::run() {
    const auto& uc = unicorn::api();
    returned_ = false;
    while (!returned_) {
        if (left_ == 0) throw ProgramFault(std::format("it does not end: at {:04x}:{:04x}", get(CS), get(IP)));
        // (in pieces, for the count: the library does not tell how many instructions a stopped run took)
        const std::size_t piece = std::min<std::size_t>(left_, 4'000'000);
        stopped_by_.reset();
        const uc_err e = uc.uc_emu_start(handle_.get(), Far{get(CS), get(IP)}.linear(), 0xFFFFFFFF, 0, piece);
        left_ -= stopped_by_ ? std::min<std::size_t>(left_, 2'000) : piece;
        if (e == UC_ERR_INSN_INVALID && !stopped_by_ && access_rights()) continue;
        if (e != UC_ERR_OK && !stopped_by_) throw ProgramFault(std::format("it crashed at {:04x}:{:04x}: {}", get(CS), get(IP), uc.uc_strerror(e)));
        if (stopped_by_) interrupt(*stopped_by_);
    }
    returned_ = false;
}

// lar r, r: of protected mode, where Windows' C library asks so whether a selector is good. Every segment is here: a present one of data.
bool Machine16::access_rights() {
    const std::uint32_t at = Far{get(CS), get(IP)}.linear();
    if (byte(at) != 0x0F || byte(at + 1) != 0x02 || byte(at + 2) < 0xC0) return false;
    static constexpr std::array<Register, 8> kRegisters = {AX, CX, DX, BX, SP, BP, SI, DI};
    set(kRegisters.at(byte(at + 2) >> 3 & 7), 0xF300);
    set(Flags, static_cast<std::uint16_t>(get(Flags) | 0x40));
    set(IP, static_cast<std::uint16_t>(get(IP) + 3));
    return true;
}

void Machine16::call(Far function, const std::vector<std::uint16_t>& arguments) {
    const Far back{get(CS), get(IP)};
    const std::uint16_t sp = get(SP);
    for (const std::uint16_t a : arguments) push(a);
    push(gate(kReturn).segment);
    push(gate(kReturn).offset);
    set(CS, function.segment);
    set(IP, function.offset);
    run();
    set(CS, back.segment);
    set(IP, back.offset);
    set(SP, sp);
}

void Machine16::interrupt(unsigned number) {
    if (number == kGateInterrupt && get(CS) == kGates) {
        const unsigned at = static_cast<unsigned>(get(IP) - 2) / 4;
        if (at == kReturn) {
            returned_ = true;
        } else if (at_gate) {
            at_gate(at);
        }
        return;
    }
    const Far own{word(number * 4 + 2), word(number * 4)};
    if (own != kNoHandler) {   // the program's own: entered as the processor does
        const std::uint16_t cs = get(CS), ip = get(IP), flags = get(Flags);
        push(flags);
        push(cs);
        push(ip);
        set(CS, own.segment);
        set(IP, own.offset);
        return;
    }
    switch (number) {
    case 0x00: throw ProgramFault(std::format("a division by zero at {:04x}:{:04x}", get(CS), get(IP)));
    case 0x06: throw ProgramFault(std::format("no instruction at {:04x}:{:04x}", get(CS), get(IP)));
    case 0x10: if (get(AX) >> 8 == 0x0F) set(AX, 0x5003), set(BX, 0); return;
    case 0x07: throw ProgramFault(std::format("a floating instruction without a coprocessor at {:04x}:{:04x}", get(CS), get(IP)));
    case 0x11: set(AX, has_coprocessor ? 0x0022 : 0x0020); return;               // (a coprocessor and a screen)
    case 0x12: set(AX, 640); return;
    case 0x16: set(AX, 0); return;
    case 0x1A:
        ticks_ += 1;
        set(CX, static_cast<std::uint16_t>(ticks_ >> 16));
        set(DX, static_cast<std::uint16_t>(ticks_));
        set(AX, 0);
        return;
    case 0x20: end(0); return;
    case 0x21: dos(); return;
    case 0x2F: set(AX, static_cast<std::uint16_t>(get(AX) & 0xFF00)); return;     // (nobody there)
    case 0x33: set(AX, 0); return;
    default: throw ProgramFault(std::format("interrupt {:02x} at {:04x}:{:04x}", number, get(CS), get(IP)));
    }
}

void Machine16::done(std::uint16_t ax) {
    set(AX, ax);
    set(Flags, static_cast<std::uint16_t>(get(Flags) & ~kCarry));
}
void Machine16::refused(std::uint16_t error) {
    set(AX, error);
    set(Flags, static_cast<std::uint16_t>(get(Flags) | kCarry));
}

// (a name that no file can have, such as one with a *, is not there)
static bool is_folder(const std::filesystem::path& path) {
    std::error_code ec;
    return std::filesystem::is_directory(path, ec);
}
static bool is_file(const std::filesystem::path& path) {
    std::error_code ec;
    return std::filesystem::is_regular_file(path, ec);
}
static bool is_there(const std::filesystem::path& path) { return is_folder(path) || is_file(path); }

std::filesystem::path Machine16::path_of(std::string_view name) const {
    if (name.size() > 1 && name[1] == ':') name.remove_prefix(2);
    std::string s = name.starts_with('\\') || name.starts_with('/') ? "" : folder_now_ + "/";
    for (const char c : name) s += c == '\\' ? '/' : c;
    s = std::filesystem::path("/" + s).lexically_normal().generic_string();      // (.. of the drive's own folder is that folder)
    while (s.starts_with('/')) s.erase(0, 1);
    while (s.ends_with('/')) s.pop_back();
    if (s.empty()) return folder;
    // (names are of no case in DOS)
    const std::filesystem::path wanted(s), parent = folder / wanted.parent_path();
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(parent, ec))
        if (text::upper(fs::to_text(entry.path().filename())) == text::upper(fs::to_text(wanted.filename()))) return entry.path();
    return folder / wanted;
}

std::uint16_t Machine16::open(const std::filesystem::path& path, bool make_new) {
    std::uint16_t n = 0;
    while (files_.contains(n)) ++n;
    files_[n] = std::make_shared<File>();
    File& f = *files_[n];
    f.path = path;
    f.changed = make_new;
    if (!make_new) f.bytes = fs::read_file(path);
    return n;
}
void Machine16::close(File& file) const {
    if (file.changed) fs::write_file(file.path, file.bytes);
    file.changed = false;
}
void Machine16::end(int exit_code) {
    for (auto& [n, f] : files_) close(*f);
    throw ProgramEnd{exit_code};
}

// The time and date of every file that the program gave none: 12:00 on 1 January 1995.
constexpr std::pair<std::uint16_t, std::uint16_t> kThen{std::uint16_t{0x6000}, std::uint16_t{0x1E21}};

// FindNext
void Machine16::find() {
    if (found_.empty()) return refused(18);
    const std::filesystem::path p = found_.back();
    found_.pop_back();
    const std::uint32_t at = transfer_.linear();
    const bool is_one = is_folder(p);
    const auto size = is_one ? std::uint32_t{0} : static_cast<std::uint32_t>(std::filesystem::file_size(p));
    const auto when = times_.contains(p) ? times_[p] : kThen;
    set_byte(at + 21, is_one ? 0x10 : kept_.contains(p) ? 0x21 : 0x20);
    set_word(at + 22, when.first);
    set_word(at + 24, when.second);
    set_word(at + 26, static_cast<std::uint16_t>(size));
    set_word(at + 28, static_cast<std::uint16_t>(size >> 16));
    set_text({transfer_.segment, static_cast<std::uint16_t>(transfer_.offset + 30)}, text::upper(fs::to_text(p.filename())));
    done(0);
}

void Machine16::dos() {
    const std::uint16_t ax = get(AX), bx = get(BX), cx = get(CX), dx = get(DX);
    const Far ds_dx{get(DS), dx};
    const auto al = static_cast<std::uint8_t>(ax);
    const auto file = [&]() -> File* {
        const auto it = files_.find(bx);
        return it == files_.end() ? nullptr : it->second.get();
    };
    switch (ax >> 8) {
    case 0x00: end(0); return;
    case 0x02: out += static_cast<char>(dx); return;
    case 0x06: if ((dx & 0xFF) != 0xFF) out += static_cast<char>(dx); return;
    case 0x09: out += text(ds_dx, '$'); return;
    case 0x0B: set(AX, static_cast<std::uint16_t>(ax & 0xFF00)); return;
    case 0x0D: case 0x0E: return;
    case 0x19: set(AX, 2); return;                                               // (drive C)
    case 0x1A: transfer_ = ds_dx; return;
    case 0x25: set_word(al * 4u, dx); set_word(al * 4u + 2, get(DS)); return;
    case 0x2A: set(CX, 1995); set(DX, 0x0101); set(AX, 0); return;               // (always the same day)
    case 0x2C: set(CX, 0x0C00); set(DX, 0); return;
    case 0x2F: set(ES, transfer_.segment); set(BX, transfer_.offset); return;
    case 0x30: set(AX, 0x1606); set(BX, 0); set(CX, 0); return;
    case 0x33: set(DX, 0); return;
    case 0x35: set(BX, word(al * 4u)); set(ES, word(al * 4u + 2)); return;
    case 0x39: case 0x3A: case 0x3B: {                                           // (folders: a new one, one less, the one to be in)
        const auto path = path_of(text(ds_dx));
        std::error_code ec;
        if ((ax >> 8) == 0x39) return is_there(path) || !std::filesystem::create_directory(path, ec) ? refused(ec ? 3 : 5) : done(0);
        if (!is_folder(path)) return refused(3);
        if ((ax >> 8) == 0x3A) return std::filesystem::is_empty(path) && std::filesystem::remove(path, ec) ? done(0) : refused(5);
        folder_now_ = path == folder ? "" : path.lexically_relative(folder).generic_string();
        done(0);
        return;
    }
    case 0x3C: {
        const auto path = path_of(text(ds_dx));
        if (!is_folder(path.parent_path())) return refused(3);
        if (is_folder(path) || kept_.contains(path)) return refused(5);
        done(open(path, true));
        return;
    }
    case 0x5B: {                                                                 // (a file that is not there yet)
        const auto path = path_of(text(ds_dx));
        if (is_there(path)) return refused(80);
        if (!is_folder(path.parent_path())) return refused(3);
        done(open(path, true));
        return;
    }
    case 0x3D: {
        const std::string name = text(ds_dx);
        const auto path = path_of(name);
        if (is_folder(path) || (kept_.contains(path) && (al & 3) != 0)) return refused(5);
        if (!is_file(path)) return refused(is_folder(path.parent_path()) ? 2 : 3);
        done(open(path, false));
        return;
    }
    case 0x3E: {
        File* f = file();
        if (f == nullptr) return refused(6);
        close(*f);
        files_.erase(bx);
        done(ax);
        return;
    }
    case 0x3F: {
        File* f = file();
        if (f == nullptr) return refused(6);
        const std::size_t count = f->is_screen || f->at >= f->bytes.size() ? 0 : std::min<std::size_t>(cx, f->bytes.size() - f->at);
        if (count != 0) write(ds_dx.linear(), Bytes(f->bytes.begin() + static_cast<std::ptrdiff_t>(f->at), f->bytes.begin() + static_cast<std::ptrdiff_t>(f->at + count)));
        f->at += count;
        done(static_cast<std::uint16_t>(count));
        return;
    }
    case 0x40: {
        File* f = file();
        if (f == nullptr) return refused(6);
        Bytes given(cx);
        if (cx != 0) unicorn::check(unicorn::api().uc_mem_read(handle_.get(), ds_dx.linear(), given.data(), given.size()), "uc_mem_read");
        if (f->is_screen) {
            out.append(given.begin(), given.end());
        } else {
            f->changed = true;
            if (f->at > 0x7FFFFFFF) return refused(5);
            f->bytes.resize(cx == 0 ? f->at : std::max(f->bytes.size(), f->at + cx));
            std::ranges::copy(given, f->bytes.begin() + static_cast<std::ptrdiff_t>(f->at));
            f->at += cx;
        }
        done(cx);
        return;
    }
    case 0x41: {
        std::error_code ec;
        const auto path = path_of(text(ds_dx));
        if (is_folder(path) || kept_.contains(path)) return refused(5);
        if (!std::filesystem::remove(path, ec)) return refused(2);
        done(0);
        return;
    }
    case 0x42: {
        File* f = file();
        if (f == nullptr) return refused(6);
        const auto by = static_cast<std::int32_t>(std::uint32_t{cx} << 16 | dx);
        const std::int64_t from = al == 0 ? 0 : al == 1 ? static_cast<std::int64_t>(f->at) : static_cast<std::int64_t>(f->bytes.size());
        f->at = static_cast<std::uint32_t>(from + by);                           // (before the beginning is no error)
        done(static_cast<std::uint16_t>(f->at));
        set(DX, static_cast<std::uint16_t>(f->at >> 16));
        return;
    }
    case 0x43: {
        const auto path = path_of(text(ds_dx));
        if (!is_there(path)) return refused(2);
        if (al == 0) set(CX, is_folder(path) ? 0x10 : kept_.contains(path) ? 0x21 : 0x20);
        else if ((cx & 1) != 0) kept_.insert(path);
        else kept_.erase(path);
        done(0);
        return;
    }
    case 0x44: {
        const File* f = file();
        if (f == nullptr) return refused(6);
        if (al == 0) set(DX, f->is_screen ? 0x80D3 : 0x0002);
        done(al == 0 ? get(DX) : std::uint16_t{0});
        return;
    }
    case 0x45: case 0x46: {                                                      // (one file with two numbers)
        const auto it = files_.find(bx);
        if (it == files_.end()) return refused(6);
        const std::shared_ptr<File> same = it->second;
        std::uint16_t n = cx;
        if ((ax >> 8) == 0x45)
            for (n = 0; files_.contains(n);) ++n;
        if (const auto old = files_.find(n); old != files_.end()) close(*old->second);
        files_[n] = same;
        done(n);
        return;
    }
    case 0x68: {
        File* f = file();
        if (f == nullptr) return refused(6);
        close(*f);
        done(0);
        return;
    }
    case 0x47: set_text({get(DS), get(SI)}, text::upper(text::replace_all(folder_now_, "/", "\\"))); done(0x0100); return;
    case 0x48: {
        if (const std::uint16_t at = take(bx); at != 0) return done(at);
        set(BX, static_cast<std::uint16_t>(most_free()));
        return refused(8);
    }
    case 0x49: give_back(get(ES)); done(ax); return;
    case 0x4A: {
        const std::uint16_t es = get(ES);
        if (resize(es, bx)) return done(ax);
        std::uint32_t most = size_of(es);
        while (most < 0xFFFF && resize(es, most + 1)) ++most;
        set(BX, static_cast<std::uint16_t>(most));
        return refused(8);
    }
    case 0x4C: end(al); return;
    case 0x4E: {
        const std::string name = text(ds_dx);
        if (name.empty() || name.ends_with('\\') || name.ends_with('/')) return refused(3);
        const std::filesystem::path pattern = path_of(name);
        found_.clear();
        std::error_code ec;
        if ((cx & 0x10) != 0 && pattern.parent_path() != folder && is_folder(pattern.parent_path()))
            for (const char* self : {".", ".."})
                if (fits(self, text::upper(fs::to_text(pattern.filename())))) found_.push_back(pattern.parent_path() / self);
        for (const auto& entry : std::filesystem::directory_iterator(pattern.parent_path(), ec))
            if ((entry.is_regular_file() || (cx & 0x10) != 0) && fits(text::upper(fs::to_text(entry.path().filename())), text::upper(fs::to_text(pattern.filename())))) found_.push_back(entry.path());
        std::ranges::sort(found_, std::greater<>());
        return find();
    }
    case 0x4F: return find();
    case 0x51: case 0x62: set(BX, prefix_); return;
    case 0x56: {
        std::error_code ec;
        std::filesystem::rename(path_of(text(ds_dx)), path_of(text({get(ES), get(DI)})), ec);
        if (ec) return refused(2);
        done(0);
        return;
    }
    case 0x57: {
        const File* f = file();
        if (f == nullptr) return refused(6);
        if (al == 1) times_[f->path] = std::pair(cx, dx);
        const auto when = times_.contains(f->path) ? times_[f->path] : kThen;
        set(CX, when.first);
        set(DX, when.second);
        done(0);
        return;
    }
    default: throw ProgramFault(std::format("DOS is asked for {:04x} at {:04x}:{:04x}", ax, get(CS), get(IP)));
    }
}

std::uint16_t Machine16::make_prefix(std::string_view command_line, std::string_view path) {
    std::string environment = "PATH=C:\\";
    environment += '\0';
    environment += '\0';
    environment += std::string_view("\1\0", 2);
    environment += path;
    environment += '\0';
    const std::uint16_t at = take(static_cast<std::uint32_t>(environment.size() / 16 + 1));
    write(at * 16u, Bytes(environment.begin(), environment.end()));
    prefix_ = take(16);
    const std::uint32_t p = prefix_ * 16u;
    set_word(p, 0x20CD);
    set_word(p + 2, static_cast<std::uint16_t>(kTop));
    set_word(p + 0x2C, at);
    set_word(p + 0x32, 20);
    set_word(p + 0x34, 0x18);
    set_word(p + 0x36, prefix_);
    for (std::uint32_t i = 0; i < 20; ++i) set_byte(p + 0x18 + i, static_cast<std::uint8_t>(i < 5 ? i : 0xFF));
    const std::string tail = command_line.empty() ? "" : " " + std::string(command_line);
    set_byte(p + 0x80, static_cast<std::uint8_t>(tail.size()));
    write(p + 0x81, Bytes(tail.begin(), tail.end()));
    set_byte(p + 0x81 + static_cast<std::uint32_t>(tail.size()), 13);
    transfer_ = {prefix_, 0x80};
    return prefix_;
}

void Machine16::start_dos_program(const Bytes& exe, std::string_view command_line) {
    const std::size_t header = word_in(exe, 8) * std::size_t{16};
    const std::size_t end = (word_in(exe, 4) - (word_in(exe, 2) != 0 ? 1 : 0)) * std::size_t{512} + word_in(exe, 2);
    if (header >= end || end > exe.size()) throw ProgramFault("its header does not fit the file");
    const std::uint16_t prefix = make_prefix(command_line, "C:\\PROGRAM.EXE");
    const std::uint32_t least = static_cast<std::uint32_t>((end - header + 15) / 16) + word_in(exe, 10) + 16;
    std::uint32_t size = most_free();   // (all there is, as most programs ask for)
    size = std::min<std::uint32_t>(size, least - word_in(exe, 10) + word_in(exe, 12));
    if (size < least || !resize(prefix, size)) throw ProgramFault("it does not fit into memory");
    set_word(prefix * 16u + 2, static_cast<std::uint16_t>(prefix + size));
    const auto load = static_cast<std::uint16_t>(prefix + 16);
    write(load * 16u, Bytes(exe.begin() + static_cast<std::ptrdiff_t>(header), exe.begin() + static_cast<std::ptrdiff_t>(end)));
    for (std::size_t i = 0; i < word_in(exe, 6); ++i) {
        const std::size_t entry = word_in(exe, 24) + i * 4;
        const std::uint32_t at = Far{static_cast<std::uint16_t>(load + word_in(exe, entry + 2)), word_in(exe, entry)}.linear();
        set_word(at, static_cast<std::uint16_t>(word(at) + load));
    }
    for (const auto& [r, v] : {std::pair{DS, prefix}, {ES, prefix}, {SS, static_cast<std::uint16_t>(load + word_in(exe, 14))}, {SP, word_in(exe, 16)},
                               {CS, static_cast<std::uint16_t>(load + word_in(exe, 22))}, {IP, word_in(exe, 20)}, {AX, std::uint16_t{0}}})
        set(r, v);
}

// A .com file: its bytes behind the prefix, all in one segment.
void Machine16::start_plain_program(const Bytes& program, std::string_view command_line) {
    if (program.size() > 0xFE00) throw ProgramFault("a .com file is not as large");
    const std::uint16_t prefix = make_prefix(command_line, "C:\\PROGRAM.COM");
    const std::uint32_t size = most_free();
    if (size < 0x1000 || !resize(prefix, size)) throw ProgramFault("it does not fit into memory");
    set_word(prefix * 16u + 2, static_cast<std::uint16_t>(prefix + size));
    write(prefix * 16u + 0x100, program);
    for (const Register r : {CS, DS, ES, SS}) set(r, prefix);
    set(IP, 0x100);
    set(SP, 0);
    push(0);
    set(AX, 0);
}

ProgramRun16 run_program16(const std::filesystem::path& program, std::string_view command_line, const std::filesystem::path& folder, std::size_t most, Coprocessor coprocessor) {
    ProgramRun16 result;
    const Bytes exe = fs::read_file(program);
    Machine16 machine(folder, most, coprocessor);
    try {
        const bool is_plain = exe.size() < 64 || exe[0] != 'M' || exe[1] != 'Z';
        const std::size_t at = is_plain ? 0 : word_in(exe, 0x3C);
        if (is_plain) {
            if (text::lower(fs::to_text(program.extension())) != ".com") throw ProgramFault("no program");
            machine.start_plain_program(exe, command_line);
            machine.run();
        } else if (word_in(exe, 24) >= 0x40 && at + 2 <= exe.size() && exe[at] == 'N' && exe[at + 1] == 'E') {
            run_windows_program(machine, exe, program, command_line);
        } else {
            machine.start_dos_program(exe, command_line);
            machine.run();
        }
        result.failed = "it returned to DOS";
    } catch (const ProgramEnd& e) {
        result.exit_code = e.exit_code;
    } catch (const ProgramFault& e) {
        result.failed = e.what();
    }
    result.out = std::move(machine.out);
    return result;
}

}  // namespace cb::build::compare
