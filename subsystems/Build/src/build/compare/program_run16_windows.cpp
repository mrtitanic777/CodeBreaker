// The Windows of program_run16.hpp: a module (NE) loaded with the libraries of its folder, and the functions of KERNEL, USER and GDI that the C library
// and small programs call. The processor is in real mode, as under Windows 3.0's: a selector is a paragraph, a handle of global memory is its segment.
#include <algorithm>
#include <array>
#include <cctype>
#include <deque>
#include <format>
#include <map>
#include <memory>
#include <utility>

#include "build/compare/machine16.hpp"
#include "core/fs.hpp"
#include "core/text.hpp"

namespace cb::build::compare {

namespace {

using enum Machine16::Register;

std::uint16_t word_in(const Bytes& b, std::size_t at) {
    if (at + 2 > b.size()) throw ProgramFault("the file ends too early");
    return static_cast<std::uint16_t>(b[at] | b[at + 1] << 8);
}
std::string name_in(const Bytes& b, std::size_t at) {
    if (at >= b.size() || at + 1 + b[at] > b.size()) throw ProgramFault("the file ends in a name");
    return std::string(b.begin() + static_cast<std::ptrdiff_t>(at) + 1, b.begin() + static_cast<std::ptrdiff_t>(at) + 1 + b[at]);
}

struct Module {
    std::string name;
    bool is_library = false;
    std::vector<std::uint16_t> segments;   // where each is
    std::uint16_t data = 0;                // the segment of its data
    std::uint32_t data_size = 0;           // ... without stack and heap
    std::uint16_t heap = 0, stack = 0, stack_offset = 0;
    Far start;
    bool has_start = false;
    std::map<unsigned, Far> entries;
    std::map<std::string, unsigned> names;
    Bytes file;
    std::size_t header = 0;
};

// The free places of a data segment behind its stack: near memory.
struct NearHeap {
    std::uint32_t low = 0, high = 0xFFF0;
    std::map<std::uint16_t, std::uint16_t> taken;
    std::uint16_t take(std::uint32_t size) {
        size = std::max<std::uint32_t>((size + 3) & ~3u, 4);
        std::uint32_t at = low;
        for (const auto& [start, length] : taken) {
            if (start - at >= size) break;
            at = start + length;
        }
        if (at + size > high) return 0;
        taken[static_cast<std::uint16_t>(at)] = static_cast<std::uint16_t>(size);
        return static_cast<std::uint16_t>(at);
    }
    std::uint32_t largest_free() const {
        std::uint32_t at = low, most = 0;
        for (const auto& [start, length] : taken) {
            most = std::max(most, start - at);
            at = start + length;
        }
        return at < high ? std::max(most, high - at) : most;
    }
};

struct Message {
    std::uint16_t window = 0, number = 0, wide = 0;
    std::uint32_t extra = 0;
};
enum : std::uint16_t { WmCreate = 1, WmDestroy = 2, WmSize = 5, WmPaint = 0x0F, WmClose = 0x10, WmQuit = 0x12, WmEraseBackground = 0x14, WmShowWindow = 0x18, WmNcCreate = 0x81, WmNcDestroy = 0x82, WmTimer = 0x113 };

struct Class {
    Far procedure;
    std::uint16_t instance = 0, extra = 0;
};
struct Window {
    Class of;
    std::string title;
    std::map<std::int16_t, std::uint32_t> words;
    bool is_dirty = false;
};

class Windows16 {
public:
    Windows16(Machine16& machine, std::string_view command_line) : m_(machine), command_line_(command_line) {
        m_.at_gate = [this](unsigned n) { called(n); };
        fill();
    }

    void run(const Bytes& exe, const std::filesystem::path& path) {
        Module& program = load(exe, path);
        const std::uint16_t prefix = m_.make_prefix(command_line_.empty() ? "" : " " + std::string(command_line_), "C:\\" + text::upper(fs::to_text(path.filename())));
        prefix_ = prefix;
        task_ = &program;
        m_.set(SS, program.data);
        m_.set(SP, program.stack_offset);
        for (Module* library : loaded_)
            if (library != &program && library->has_start) begin_library(*library);
        for (const auto& [r, v] : {std::pair{DS, program.data}, {ES, prefix}, {DI, program.data}, {SI, std::uint16_t{0}}, {BX, program.stack}, {CX, program.heap}, {AX, std::uint16_t{0}},
                                   {BP, std::uint16_t{0}}, {CS, program.start.segment}, {IP, program.start.offset}})
            m_.set(r, v);
        try {
            m_.run();
        } catch (const ProgramEnd&) {      // Windows lets the libraries go
            m_.set(SS, program.data);
            m_.set(SP, program.stack_offset);
            for (const auto& library : modules_)
                if (const auto wep = library->names.find("WEP"); library.get() != &program && wep != library->names.end()) m_.call(entry_of(*library, wep->second), {0});
            throw;
        }
    }

private:
    // What a function was given; its places are those of the words `types` names: w a word, l a long, p a far pointer, s one to a text.
    class Given {
    public:
        Given(const Machine16& m, std::string_view types) : m_(m) {
            std::uint32_t at = m.get(SS) * 16u + m.get(SP) + 4;
            for (std::size_t i = types.size(); i-- > 0;) {
                places_.insert(places_.begin(), at);
                at += types[i] == 'w' ? 2 : 4;
                size_ += types[i] == 'w' ? 2u : 4u;
            }
        }
        std::uint16_t w(std::size_t i) const { return m_.word(places_.at(i)); }
        std::uint32_t l(std::size_t i) const { return m_.word(places_.at(i)) | std::uint32_t{m_.word(places_.at(i) + 2)} << 16; }
        Far p(std::size_t i) const { return {m_.word(places_.at(i) + 2), m_.word(places_.at(i))}; }
        std::string s(std::size_t i) const {
            const Far at = p(i);
            return at.segment == 0 ? "#" + std::to_string(at.offset) : m_.text(at);
        }
        std::uint16_t size() const { return size_; }

    private:
        const Machine16& m_;
        std::vector<std::uint32_t> places_;
        std::uint16_t size_ = 0;
    };
    using Answer = std::function<std::uint32_t(const Given&)>;
    struct Function {
        std::string name, types;
        Answer answer;
        bool keeps_registers = false;   // the answer sets the registers itself
        bool is_cdecl = false;
    };

    // ---- modules ----

    Module& load(const Bytes& exe, const std::filesystem::path& path) {
        modules_.push_back(std::make_unique<Module>());
        Module& module = *modules_.back();
        module.file = exe;
        const Bytes& b = module.file;
        const std::size_t h = module.header = word_in(b, 0x3C);
        const std::uint16_t flags = word_in(b, h + 0x0C), auto_data = word_in(b, h + 0x0E);
        module.is_library = (flags & 0x8000) != 0;
        module.name = text::upper(name_in(b, h + word_in(b, h + 0x26)));
        module.heap = word_in(b, h + 0x10);
        module.stack = std::max<std::uint16_t>(word_in(b, h + 0x12), module.is_library ? 0 : 5120);
        const std::size_t table = h + word_in(b, h + 0x22);
        const unsigned shift = word_in(b, h + 0x32);
        const unsigned count = word_in(b, h + 0x1C);
        for (unsigned i = 0; i < count; ++i) {
            const std::size_t e = table + i * std::size_t{8};
            const std::size_t at = std::size_t{word_in(b, e)} << shift;
            const std::size_t length = at == 0 ? 0 : word_in(b, e + 2) == 0 ? 0x10000 : word_in(b, e + 2);
            const std::uint32_t least = word_in(b, e + 6) == 0 ? 0x10000 : word_in(b, e + 6);
            const bool is_data = i + 1 == auto_data;
            const std::uint16_t place = m_.take(is_data ? 0x1000 : (least + 15) / 16);
            if (place == 0) throw ProgramFault("it does not fit into memory");
            if (at + length > b.size()) throw ProgramFault("a segment is not in the file");
            m_.write(place * 16u, Bytes(std::max<std::size_t>(least, length)));
            m_.write(place * 16u, Bytes(b.begin() + static_cast<std::ptrdiff_t>(at), b.begin() + static_cast<std::ptrdiff_t>(at + length)));
            module.segments.push_back(place);
            if (is_data) {
                module.data = place;
                module.data_size = least;
            }
        }
        const std::uint16_t sp = word_in(b, h + 0x18), ip = word_in(b, h + 0x14), cs = word_in(b, h + 0x16);
        module.stack_offset = static_cast<std::uint16_t>((sp != 0 ? sp : module.data_size + module.stack) & ~1u);
        module.has_start = cs != 0;
        if (cs != 0) module.start = {segment_of(module, cs), ip};
        heaps_[module.data].low = ((module.is_library ? module.data_size + 0x10 : std::max<std::uint32_t>(module.stack_offset, module.data_size)) + 0x0F) & ~0xFu;
        read_entries(module);
        relocate(module, path);
        loaded_.push_back(&module);
        return module;
    }

    static std::uint16_t segment_of(const Module& module, unsigned number) {
        if (number == 0 || number > module.segments.size()) throw ProgramFault("there is no segment " + std::to_string(number));
        return module.segments[number - 1];
    }

    void read_entries(Module& module) {
        const Bytes& b = module.file;
        std::size_t at = module.header + word_in(b, module.header + 4);
        for (unsigned ordinal = 1; b.at(at) != 0;) {
            const unsigned count = b[at], kind = b.at(at + 1);
            at += 2;
            for (unsigned i = 0; i < count; ++i, ++ordinal) {
                if (kind == 0) continue;
                const bool is_movable = kind == 0xFF;
                const unsigned flags = b.at(at), segment = is_movable ? b.at(at + 3) : kind;
                const std::uint16_t offset = word_in(b, at + (is_movable ? 4 : 1));
                at += is_movable ? 6 : 3;
                const Far place = kind == 0xFE ? Far{0, offset} : Far{segment_of(module, segment), offset};
                module.entries[ordinal] = place;
                if ((flags & 1) != 0 && kind != 0xFE) enter_with_data(module, place, (flags & 2) != 0);
            }
        }
        for (const bool resident : {true, false}) {
            std::size_t n = resident ? module.header + word_in(b, module.header + 0x26) : word_in(b, module.header + 0x2C) | std::size_t{word_in(b, module.header + 0x2E)} << 16;
            if (!resident && word_in(b, module.header + 0x20) == 0) continue;
            for (bool is_first = true; b.at(n) != 0; is_first = false) {
                const std::string name = name_in(b, n);
                n += 1 + name.size();
                if (!is_first) module.names[text::upper(name)] = word_in(b, n);
                n += 2;
            }
        }
    }
    // The loader puts the data segment into what an exported function begins with (push ds / pop ax / nop).
    void enter_with_data(const Module& module, Far place, bool has_data) {
        const std::uint32_t at = place.linear();
        const std::array<std::uint8_t, 3> begin = {m_.byte(at), m_.byte(at + 1), m_.byte(at + 2)};
        if (begin != std::array<std::uint8_t, 3>{0x1E, 0x58, 0x90} && begin != std::array<std::uint8_t, 3>{0x8C, 0xD8, 0x90}) return;
        if (module.is_library && has_data) {
            m_.set_byte(at, 0xB8);
            m_.set_word(at + 1, module.data);
        } else if (!module.is_library) {
            m_.write(at, Bytes(3, 0x90));
        }
    }

    void relocate(Module& module, const std::filesystem::path& path) {
        const Bytes& b = module.file;
        const std::size_t h = module.header, table = h + word_in(b, h + 0x22);
        for (std::size_t i = 0; i < module.segments.size(); ++i) {
            const std::size_t e = table + i * 8, length = word_in(b, e + 2) == 0 ? 0x10000 : word_in(b, e + 2);
            if ((word_in(b, e + 4) & 0x100) == 0) continue;
            std::size_t at = (std::size_t{word_in(b, e)} << word_in(b, h + 0x32)) + length;
            const unsigned count = word_in(b, at);
            at += 2;
            for (unsigned r = 0; r < count; ++r, at += 8) {
                const unsigned kind = b.at(at) & 0x0F, target = b.at(at + 1) & 3;
                const std::uint16_t first = word_in(b, at + 4), second = word_in(b, at + 6);
                if (target == 3) {
                    if (!m_.has_coprocessor) take_over(module.segments[i] * 16u + word_in(b, at + 2), first);
                    continue;
                }
                Far to;
                if (target == 0) {
                    if ((first & 0xFF) == 0xFF) to = entry_of(module, second);
                    else to = {segment_of(module, first & 0xFF), second};
                } else {
                    const std::string from = text::upper(name_in(b, h + word_in(b, h + 0x2A) + word_in(b, h + word_in(b, h + 0x28) + (first - 1) * std::size_t{2})));
                    to = target == 1 ? imported(from, second, path) : imported(from, name_in(b, h + word_in(b, h + 0x2A) + second), path);
                }
                put(module.segments[i] * 16u, word_in(b, at + 2), kind, (b[at + 1] & 4) != 0, to);
            }
        }
    }
    // A floating instruction (FWAIT, perhaps a segment's prefix, the instruction) becomes the interrupt that computes it: 34h to 3Bh for D8h to DFh, 3Ch with a
    // prefix, which goes into the upper bits of the next byte, 3Dh for a lone FWAIT.
    void take_over(std::uint32_t at, unsigned kind) {
        struct Added {
            std::uint16_t first, second;
        };
        static constexpr Added kAdded[] = {{0xFE32, 0x4000}, {0x0632, 0x8000}, {0x0E32, 0xC000}, {0x1632, 0}, {0x5C32, 0}, {0xA23D, 0}};    // DS, SS, CS, ES, none, FWAIT
        if (kind == 0 || kind > std::size(kAdded)) throw ProgramFault("a floating instruction of kind " + std::to_string(kind));
        const Added& added = kAdded[kind - 1];
        m_.set_word(at, static_cast<std::uint16_t>(m_.word(at) + added.first));
        if (added.second != 0) m_.set_word(at + 1, static_cast<std::uint16_t>(m_.word(at + 1) + added.second));
    }
    void put(std::uint32_t segment, std::uint16_t offset, unsigned kind, bool is_added, Far to) {
        for (unsigned links = 0; links < 0x10000; ++links) {
            const std::uint32_t at = segment + offset;
            const std::uint16_t next = m_.word(at);
            switch (kind) {
            case 0: m_.set_byte(at, static_cast<std::uint8_t>(to.offset + (is_added ? next : 0))); return;
            case 2: m_.set_word(at, static_cast<std::uint16_t>(to.segment + (is_added ? next : 0))); break;
            case 3:
                m_.set_word(at, static_cast<std::uint16_t>(to.offset + (is_added ? next : 0)));
                m_.set_word(at + 2, static_cast<std::uint16_t>(to.segment + (is_added ? m_.word(at + 2) : 0)));
                break;
            case 5: m_.set_word(at, static_cast<std::uint16_t>(to.offset + (is_added ? next : 0))); break;
            default: throw ProgramFault("a relocation of kind " + std::to_string(kind));
            }
            if (is_added || next == 0xFFFF) return;
            offset = next;
        }
        throw ProgramFault("a chain of relocations without an end");
    }
    static Far entry_of(const Module& module, unsigned ordinal) {
        const auto it = module.entries.find(ordinal);
        if (it == module.entries.end()) throw ProgramFault(std::format("{} has no entry {}", module.name, ordinal));
        return it->second;
    }

    Module* library(const std::string& name, const std::filesystem::path& beside) {
        for (const auto& m : modules_)
            if (m->name == name) return m.get();
        std::error_code ec;
        for (const auto& entry : std::filesystem::directory_iterator(beside.has_parent_path() ? beside.parent_path() : ".", ec))
            if (text::upper(fs::to_text(entry.path().filename())) == name + ".DLL") return &load(fs::read_file(entry.path()), entry.path());
        return nullptr;
    }
    bool is_system(const std::string& module) const { return module == "KERNEL" || module == "USER" || module == "GDI" || module == "KEYBOARD" || (module == "WIN87EM" && m_.has_coprocessor); }

    Far imported(const std::string& from, unsigned ordinal, const std::filesystem::path& path) {
        if (!is_system(from))
            if (const Module* m = library(from, path)) return entry_of(*m, ordinal);
        return system_place(from + "." + std::to_string(ordinal));
    }
    Far system_place(const std::string& key) {
        // (numbers, not functions)
        const std::map<std::string, int> kNumbers = {{"KERNEL.178", flags()}, {"KERNEL.__WINFLAGS", flags()}, {"KERNEL.113", 12}, {"KERNEL.114", 0x1000}, {"KERNEL.183", 0}, {"KERNEL.193", 0x40}, {"KERNEL.194", 0xF000}};
        if (const auto it = kNumbers.find(key); it != kNumbers.end()) return {0, static_cast<std::uint16_t>(it->second)};
        const auto [it, is_new] = gates_.try_emplace(key, static_cast<unsigned>(gate_names_.size()) + 1);
        if (is_new) gate_names_.push_back(key);
        return Machine16::gate(it->second);
    }
    Far imported(const std::string& from, const std::string& name, const std::filesystem::path& path) {
        if (from == "KERNEL" && text::upper(name) == "__WINFLAGS") return system_place(from + "." + text::upper(name));
        const Module* m = is_system(from) ? nullptr : library(from, path);
        if (m == nullptr) throw ProgramFault(from + "." + name + " is not here");
        const auto it = m->names.find(text::upper(name));
        if (it == m->names.end()) throw ProgramFault(from + " has no " + name);
        return entry_of(*m, it->second);
    }

    void begin_library(const Module& library) {
        for (const auto& [r, v] : {std::pair{DS, library.data}, {DI, library.data != 0 ? library.data : library.segments.at(0)}, {CX, library.heap}, {ES, std::uint16_t{0}}, {SI, std::uint16_t{0}}}) m_.set(r, v);
        m_.call(library.start, {});
        if (m_.get(AX) == 0) throw ProgramFault("the library " + library.name + " does not begin");
    }

    // ---- calls ----

    void called(unsigned number) {
        const std::string& key = gate_names_.at(number - 1);
        const auto it = functions_.find(key);
        if (it == functions_.end()) {
            const Far back{m_.word(m_.get(SS) * 16u + m_.get(SP) + 2), m_.word(m_.get(SS) * 16u + m_.get(SP))};
            throw ProgramFault(std::format("Windows is asked for {} at {:04x}:{:04x}", key, back.segment, back.offset));
        }
        const Function& f = it->second;
        const Given given(m_, f.types);
        const std::uint32_t result = f.answer(given);
        const std::uint16_t ip = m_.pop(), cs = m_.pop();
        if (!f.is_cdecl) m_.set(SP, static_cast<std::uint16_t>(m_.get(SP) + given.size()));
        m_.set(CS, cs);
        m_.set(IP, ip);
        if (f.keeps_registers) return;
        m_.set(AX, static_cast<std::uint16_t>(result));
        m_.set(DX, static_cast<std::uint16_t>(result >> 16));
    }
    void add(std::string_view key, std::string_view name, std::string_view types, Answer answer) { functions_[std::string(key)] = {std::string(name), std::string(types), std::move(answer)}; }
    void say(const std::string& line) { m_.out += line + "\n"; }
    static std::uint32_t pair(Far at) { return std::uint32_t{at.segment} << 16 | at.offset; }

    std::uint32_t send(const Message& message) {
        const auto it = windows_.find(message.window);
        if (it == windows_.end()) return 0;
        m_.set(AX, it->second.of.instance);
        m_.call(it->second.of.procedure, {message.window, message.number, message.wide, static_cast<std::uint16_t>(message.extra >> 16), static_cast<std::uint16_t>(message.extra)});
        return std::uint32_t{m_.get(DX)} << 16 | m_.get(AX);
    }
    std::uint16_t create(const Given& g, std::size_t at) {
        const std::string name = g.s(at);
        const auto it = classes_.find(text::upper(name));
        if (it == classes_.end()) return 0;
        const auto window = static_cast<std::uint16_t>(0x1000 + 16 * ++windows_made_);
        windows_[window] = {it->second, g.s(at + 1), {}, true};
        say("window " + name + ": " + g.s(at + 1));
        const std::uint16_t block = m_.take(3);
        const std::array<std::uint32_t, 5> longs = {pair(g.p(at + 10)), 0, 0, 0, 0};
        m_.set_word(block * 16u, static_cast<std::uint16_t>(longs[0]));
        m_.set_word(block * 16u + 2, static_cast<std::uint16_t>(longs[0] >> 16));
        for (std::uint32_t i = 0; i < 7; ++i) m_.set_word(block * 16u + 4 + i * 2, g.w(at + 9 - i));   // (instance, menu, parent, cy, cx, y, x)
        m_.set_word(block * 16u + 18, static_cast<std::uint16_t>(g.l(at + 2)));
        m_.set_word(block * 16u + 20, static_cast<std::uint16_t>(g.l(at + 2) >> 16));
        for (const std::uint16_t message : {std::uint16_t{WmNcCreate}, std::uint16_t{WmCreate}}) {
            const std::uint32_t result = send({window, message, 0, pair({block, 0})});
            if (message == WmNcCreate ? static_cast<std::uint16_t>(result) == 0 : static_cast<std::uint16_t>(result) == 0xFFFF) {
                windows_.erase(window);
                m_.give_back(block);
                return 0;
            }
        }
        m_.give_back(block);
        return window;
    }
    void destroy(std::uint16_t window) {
        if (!windows_.contains(window)) return;
        send({window, WmDestroy, 0, 0});
        send({window, WmNcDestroy, 0, 0});
        windows_.erase(window);
    }
    // The next message; none when `waits` is false and there is none.
    std::optional<Message> next(bool waits) {
        if (!queue_.empty()) {
            const Message m = queue_.front();
            queue_.pop_front();
            return m;
        }
        if (quits_) return Message{0, WmQuit, *quits_, 0};
        for (const auto& [window, w] : windows_)
            if (w.is_dirty) return Message{window, WmPaint, 0, 0};
        if (!waits) return std::nullopt;
        if (!timers_.empty()) return Message{timers_.front().first, WmTimer, timers_.front().second, 0};
        if (windows_.empty()) throw ProgramFault("it waits for a message for ever");
        return Message{windows_.begin()->first, WmClose, 0, 0};   // (the user has seen enough)
    }
    void write_message(Far at, const Message& message) {
        const std::array<std::uint16_t, 9> words = {message.window, message.number, message.wide, static_cast<std::uint16_t>(message.extra), static_cast<std::uint16_t>(message.extra >> 16), 0, 0, 0, 0};
        for (std::uint32_t i = 0; i < words.size(); ++i) m_.set_word(at.linear() + i * 2, words[i]);
    }
    std::uint32_t default_procedure(const Given& g) {
        switch (g.w(1)) {
        case WmNcCreate: case WmEraseBackground: return 1;
        case WmClose: destroy(g.w(0)); return 0;
        case WmPaint: if (const auto it = windows_.find(g.w(0)); it != windows_.end()) it->second.is_dirty = false; return 0;
        default: return 0;
        }
    }

    // wsprintf: the arguments from `at` on
    std::string formatted(const std::string& format, std::uint32_t at) const {
        std::string out;
        const auto take = [&] {
            const std::uint16_t v = m_.word(at);
            at += 2;
            return v;
        };
        for (std::size_t i = 0; i < format.size(); ++i) {
            if (format[i] != '%' || i + 1 == format.size() || format[i + 1] == '%') {
                out += format[i];
                if (format[i] == '%') ++i;
                continue;
            }
            bool left = false, zeros = false, sharp = false, is_long = false;
            std::size_t width = 0, most = std::string::npos;
            for (++i; i < format.size() && std::string_view("-0#").find(format[i]) != std::string_view::npos; ++i) (format[i] == '-' ? left : format[i] == '0' ? zeros : sharp) = true;
            for (; i < format.size() && std::isdigit(static_cast<unsigned char>(format[i])) != 0; ++i) width = width * 10 + static_cast<std::size_t>(format[i] - '0');
            if (i < format.size() && format[i] == '.')
                for (most = 0, ++i; i < format.size() && std::isdigit(static_cast<unsigned char>(format[i])) != 0; ++i) most = most * 10 + static_cast<std::size_t>(format[i] - '0');
            if (i < format.size() && (format[i] == 'l' || format[i] == 'h')) is_long = format[i++] == 'l';
            const char kind = i < format.size() ? format[i] : 'd';
            std::string one;
            if (kind == 's') {
                const std::uint16_t offset = take();
                one = m_.text({take(), offset}).substr(0, most);
            } else if (kind == 'c') {
                one = static_cast<char>(take());
            } else {
                std::uint32_t v = take();
                if (is_long) v |= std::uint32_t{take()} << 16;
                const bool is_signed = kind == 'd' || kind == 'i';
                if (!is_long && is_signed) v = static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<std::int16_t>(v)));
                one = is_signed ? std::to_string(static_cast<std::int32_t>(v)) : kind == 'u' ? std::to_string(v) : kind == 'X' ? std::format("{:X}", v) : std::format("{:x}", v);
                if (sharp && !is_signed && kind != 'u') one = (kind == 'X' ? "0X" : "0x") + one;
            }
            if (one.size() < width) one = left ? one + std::string(width - one.size(), ' ') : std::string(width - one.size(), zeros ? '0' : ' ') + one;
            out += one;
        }
        return out;
    }

    NearHeap& near_heap() {
        const auto it = heaps_.find(m_.get(DS));
        if (it == heaps_.end()) throw ProgramFault("near memory of a segment without a heap");
        return it->second;
    }
    std::uint32_t copied(Far to, std::string_view s) {
        m_.set_text(to, s);
        return pair(to);
    }

    void fill() {
        fill_kernel();
        fill_user();
    }

    void fill_kernel() {
        add("KERNEL.1", "FatalExit", "w", [](const Given& g) -> std::uint32_t { throw ProgramFault("FatalExit " + std::to_string(g.w(0))); });
        add("KERNEL.137", "FatalAppExit", "ws", [](const Given& g) -> std::uint32_t { throw ProgramFault("FatalAppExit: " + g.s(1)); });
        add("KERNEL.3", "GetVersion", "", [](const Given&) { return 0x06160A03u; });
        // The library of floating point, for a processor that has a coprocessor. It computes with 64 bits from the beginning (0) and after a reset (1); 4 and 5
        // set and tell how it computes. (No error stops the program here, whatever it asks for.)
        add("WIN87EM.1", "__fpMath", "", [this](const Given&) -> std::uint32_t {
            switch (const std::uint16_t what = m_.get(BX); what) {
                case 0: case 1: m_.set_coprocessor_control(0x133F); return 0;
                case 2: case 3: return 0;
                case 4: m_.set_coprocessor_control(m_.get(AX) | 0x3F); return 0;
                case 5: return m_.coprocessor_control();
                case 11: return 1;
                default: throw ProgramFault(std::format("WIN87EM is asked for its function {}", what));
            }
        });
        add("KERNEL.132", "GetWinFlags", "", [this](const Given&) { return std::uint32_t{flags()}; });
        // (another selector for the same memory: here the segment itself)
        add("KERNEL.170", "AllocCStoDSAlias", "w", [](const Given& g) { return std::uint32_t{g.w(0)}; });
        add("KERNEL.171", "AllocDStoCSAlias", "w", [](const Given& g) { return std::uint32_t{g.w(0)}; });
        add("KERNEL.176", "FreeSelector", "w", [](const Given&) { return 0u; });
        add("KERNEL.30", "WaitEvent", "w", [](const Given&) { return 0u; });
        add("KERNEL.91", "InitTask", "", [this](const Given&) {
            const auto low = static_cast<std::uint16_t>(task_->data_size);
            m_.set_word(task_->data * 16u + 10, low);
            m_.set_word(task_->data * 16u + 12, m_.get(SP));
            m_.set_word(task_->data * 16u + 14, task_->stack_offset);
            for (const auto& [r, v] : {std::pair{AX, std::uint16_t{1}}, {CX, low}, {DX, std::uint16_t{1}}, {SI, std::uint16_t{0}}, {DI, task_->data}, {ES, prefix_}, {BX, std::uint16_t{0x81}}}) m_.set(r, v);
            // (the line without what separates it from the name)
            if (m_.byte(prefix_ * 16u + 0x81) == ' ') m_.set(BX, 0x82);
            const std::uint32_t tail = prefix_ * 16u + 0x80;
            m_.set_byte(tail + 1 + m_.byte(tail), 0);
            return 0u;
        });
        functions_["KERNEL.91"].keeps_registers = true;
        add("KERNEL.102", "Dos3Call", "", [this](const Given&) {
            m_.dos();
            return 0u;
        });
        functions_["KERNEL.102"].keeps_registers = true;
        add("KERNEL.131", "GetDOSEnvironment", "", [this](const Given&) { return pair({m_.word(prefix_ * 16u + 0x2C), 0}); });
        add("KERNEL.36", "GetCurrentTask", "", [this](const Given&) { return std::uint32_t{prefix_}; });
        add("KERNEL.37", "GetCurrentPDB", "", [this](const Given&) { return std::uint32_t{prefix_}; });
        add("KERNEL.107", "SetErrorMode", "w", [](const Given&) { return 0u; });
        for (const char* key : {"KERNEL.23", "KERNEL.24"}) add(key, "LockSegment", "w", [](const Given& g) { return std::uint32_t{g.w(0)}; });
        add("KERNEL.49", "GetModuleFileName", "wpw", [this](const Given& g) {
            std::string name = "C:\\PROGRAM.EXE";
            for (const auto& module : modules_)
                if (module->is_library && module->data == g.w(0)) name = "C:\\" + module->name + ".DLL";
            name = name.substr(0, g.w(2) == 0 ? 0 : g.w(2) - 1u);
            copied(g.p(1), name);
            return static_cast<std::uint32_t>(name.size());
        });
        add("KERNEL.51", "MakeProcInstance", "pw", [this](const Given& g) {   // mov ax, data / jmp far
            const std::uint16_t at = m_.take(1);
            const Far to = g.p(0);
            m_.write(at * 16u, {0xB8, static_cast<std::uint8_t>(g.w(1)), static_cast<std::uint8_t>(g.w(1) >> 8), 0xEA, static_cast<std::uint8_t>(to.offset), static_cast<std::uint8_t>(to.offset >> 8),
                                static_cast<std::uint8_t>(to.segment), static_cast<std::uint8_t>(to.segment >> 8)});
            return pair({at, 0});
        });
        add("KERNEL.52", "FreeProcInstance", "p", [this](const Given& g) {
            m_.give_back(g.p(0).segment);
            return 1u;
        });
        add("KERNEL.15", "GlobalAlloc", "wl", [this](const Given& g) {
            const std::uint32_t paragraphs = std::max<std::uint32_t>((g.l(1) + 15) / 16, 1);
            const std::uint16_t at = m_.take(paragraphs);
            if (at != 0) m_.write(at * 16u, Bytes(paragraphs * std::size_t{16}, (g.w(0) & 0x40) != 0 ? 0 : 0xCC));
            return std::uint32_t{at};
        });
        add("KERNEL.16", "GlobalReAlloc", "wlw", [this](const Given& g) {
            const std::uint32_t paragraphs = std::max<std::uint32_t>((g.l(1) + 15) / 16, 1), old = m_.size_of(g.w(0));
            if ((g.w(2) & 0x80) != 0 || m_.resize(g.w(0), paragraphs)) return std::uint32_t{g.w(0)};
            const std::uint16_t at = m_.take(paragraphs);
            if (at == 0) return 0u;
            Bytes kept(std::min(old, paragraphs) * std::size_t{16});
            for (std::size_t i = 0; i < kept.size(); ++i) kept[i] = m_.byte(g.w(0) * 16u + static_cast<std::uint32_t>(i));
            m_.write(at * 16u, kept);
            m_.give_back(g.w(0));
            return std::uint32_t{at};
        });
        add("KERNEL.17", "GlobalFree", "w", [this](const Given& g) {
            m_.give_back(g.w(0));
            return 0u;
        });
        add("KERNEL.18", "GlobalLock", "w", [](const Given& g) { return pair({g.w(0), 0}); });
        add("KERNEL.19", "GlobalUnlock", "w", [](const Given&) { return 0u; });
        add("KERNEL.20", "GlobalSize", "w", [this](const Given& g) { return m_.size_of(g.w(0)) * 16; });
        add("KERNEL.21", "GlobalHandle", "w", [](const Given& g) { return pair({g.w(0), g.w(0)}); });
        add("KERNEL.22", "GlobalFlags", "w", [](const Given&) { return 0u; });
        add("KERNEL.4", "LocalInit", "www", [this](const Given& g) {
            const std::uint16_t segment = g.w(0) == 0 ? m_.get(DS) : g.w(0);
            NearHeap& heap = heaps_[segment];
            if (g.w(1) != 0) heap.low = g.w(1);
            return 1u;
        });
        add("KERNEL.5", "LocalAlloc", "ww", [this](const Given& g) {
            const std::uint16_t at = near_heap().take(g.w(1));
            if (at != 0 && (g.w(0) & 0x40) != 0) m_.write(m_.get(DS) * 16u + at, Bytes(near_heap().taken.at(at)));
            return std::uint32_t{at};
        });
        add("KERNEL.6", "LocalReAlloc", "www", [this](const Given& g) {
            NearHeap& heap = near_heap();
            const auto it = heap.taken.find(g.w(0));
            if (it == heap.taken.end()) return 0u;
            if (g.w(1) <= it->second) return std::uint32_t{g.w(0)};
            const std::uint16_t size = it->second, at = heap.take(g.w(1));
            if (at == 0) return 0u;
            for (std::uint32_t i = 0; i < size; ++i) m_.set_byte(m_.get(DS) * 16u + at + i, m_.byte(m_.get(DS) * 16u + g.w(0) + i));
            heap.taken.erase(g.w(0));
            return std::uint32_t{at};
        });
        add("KERNEL.7", "LocalFree", "w", [this](const Given& g) { return near_heap().taken.erase(g.w(0)) != 0 ? 0u : std::uint32_t{g.w(0)}; });
        add("KERNEL.13", "LocalCompact", "w", [this](const Given&) { return near_heap().largest_free(); });
        for (const char* key : {"KERNEL.8", "KERNEL.11"}) add(key, "LocalLock", "w", [](const Given& g) { return std::uint32_t{g.w(0)}; });
        for (const char* key : {"KERNEL.9", "KERNEL.12"}) add(key, "LocalUnlock", "w", [](const Given&) { return 0u; });
        add("KERNEL.10", "LocalSize", "w", [this](const Given& g) {
            const NearHeap& heap = near_heap();
            const auto it = heap.taken.find(g.w(0));
            return it == heap.taken.end() ? 0u : std::uint32_t{it->second};
        });
        add("KERNEL.88", "lstrcpy", "ps", [this](const Given& g) { return copied(g.p(0), g.s(1)); });
        add("KERNEL.89", "lstrcat", "ss", [this](const Given& g) { return copied(g.p(0), g.s(0) + g.s(1)); });
        add("KERNEL.90", "lstrlen", "s", [](const Given& g) { return static_cast<std::uint32_t>(g.s(0).size()); });
        add("KERNEL.115", "OutputDebugString", "s", [this](const Given& g) {
            m_.out += g.s(0);
            return 0u;
        });
        add("KERNEL.47", "GetModuleHandle", "s", [this](const Given& g) {
            for (const auto& module : modules_)
                if (module->name == text::upper(g.s(0))) return std::uint32_t{module->data};
            return 0u;
        });
        add("KERNEL.50", "GetProcAddress", "ws", [this](const Given& g) {
            for (const auto& module : modules_) {
                if (module->data != g.w(0)) continue;
                const auto it = module->names.find(text::upper(g.s(1)));
                const unsigned ordinal = it != module->names.end() ? it->second : g.p(1).segment == 0 ? g.p(1).offset : 0u;
                if (module->entries.contains(ordinal)) return pair(entry_of(*module, ordinal));
            }
            return 0u;
        });
    }

    void fill_user() {
        add("USER.5", "InitApp", "w", [](const Given&) { return 1u; });
        add("USER.1", "MessageBox", "wssw", [this](const Given& g) {
            say("box " + g.s(2) + ": " + g.s(1));
            return 1u;
        });
        add("USER.420", "wsprintf", "", [this](const Given&) {
            const std::uint32_t at = m_.get(SS) * 16u + m_.get(SP) + 4;
            const std::string s = formatted(m_.text({m_.word(at + 6), m_.word(at + 4)}), at + 8);
            copied({m_.word(at + 2), m_.word(at)}, s);
            return static_cast<std::uint32_t>(s.size());
        });
        functions_["USER.420"].is_cdecl = true;
        add("USER.421", "wvsprintf", "psp", [this](const Given& g) {
            const std::string s = formatted(g.s(1), g.p(2).linear());
            copied(g.p(0), s);
            return static_cast<std::uint32_t>(s.size());
        });
        add("USER.430", "lstrcmp", "ss", [](const Given& g) { return static_cast<std::uint32_t>(g.s(0).compare(g.s(1))); });
        add("USER.471", "lstrcmpi", "ss", [](const Given& g) { return static_cast<std::uint32_t>(text::upper(g.s(0)).compare(text::upper(g.s(1)))); });
        for (const char* key : {"USER.431", "USER.432"}) {
            const bool is_upper = std::string_view(key).ends_with('1');
            add(key, "AnsiUpper", "p", [this, is_upper](const Given& g) {
                const auto turned = [&](char c) { return static_cast<char>(is_upper ? std::toupper(static_cast<unsigned char>(c)) : std::tolower(static_cast<unsigned char>(c))); };
                if (g.p(0).segment == 0) return static_cast<std::uint32_t>(static_cast<unsigned char>(turned(static_cast<char>(g.w(0)))));
                std::string s = g.s(0);
                for (char& c : s) c = turned(c);
                return copied(g.p(0), s);
            });
        }
        for (const char* key : {"USER.13", "USER.15"}) add(key, "GetTickCount", "", [this](const Given&) { return ticks_ += 55; });
        for (const char* key : {"USER.173", "USER.174"}) add(key, "LoadCursor", "wp", [](const Given&) { return 0x2222u; });
        add("USER.57", "RegisterClass", "p", [this](const Given& g) {
            const std::uint32_t at = g.p(0).linear();
            const Far name{m_.word(at + 24), m_.word(at + 22)};
            classes_[text::upper(m_.text(name))] = {{m_.word(at + 4), m_.word(at + 2)}, m_.word(at + 10), m_.word(at + 8)};
            return 0xC001u;
        });
        add("USER.41", "CreateWindow", "sslwwwwwwwp", [this](const Given& g) { return std::uint32_t{create(g, 0)}; });
        add("USER.452", "CreateWindowEx", "lsslwwwwwwwp", [this](const Given& g) { return std::uint32_t{create(g, 1)}; });
        add("USER.42", "ShowWindow", "ww", [this](const Given& g) {
            send({g.w(0), WmShowWindow, 1, 0});
            send({g.w(0), WmSize, 0, 200u << 16 | 300u});
            return 0u;
        });
        add("USER.124", "UpdateWindow", "w", [this](const Given& g) {
            if (const auto it = windows_.find(g.w(0)); it != windows_.end() && it->second.is_dirty) send({g.w(0), WmPaint, 0, 0});
            return 0u;
        });
        add("USER.108", "GetMessage", "pwww", [this](const Given& g) {
            const Message m = *next(true);
            write_message(g.p(0), m);
            return m.number == WmQuit ? 0u : 1u;
        });
        add("USER.109", "PeekMessage", "pwwww", [this](const Given& g) {
            const auto m = next(false);
            if (!m) return 0u;
            write_message(g.p(0), *m);
            if ((g.w(4) & 1) == 0 && m->number != WmPaint && m->number != WmQuit) queue_.push_front(*m);
            return 1u;
        });
        add("USER.113", "TranslateMessage", "p", [](const Given&) { return 0u; });
        add("USER.114", "DispatchMessage", "p", [this](const Given& g) {
            const std::uint32_t at = g.p(0).linear();
            return send({m_.word(at), m_.word(at + 2), m_.word(at + 4), m_.word(at + 6) | std::uint32_t{m_.word(at + 8)} << 16});
        });
        add("USER.107", "DefWindowProc", "wwwl", [this](const Given& g) { return default_procedure(g); });
        add("USER.6", "PostQuitMessage", "w", [this](const Given& g) {
            quits_ = g.w(0);
            return 0u;
        });
        add("USER.110", "PostMessage", "wwwl", [this](const Given& g) {
            queue_.push_back({g.w(0), g.w(1), g.w(2), g.l(3)});
            return 1u;
        });
        add("USER.111", "SendMessage", "wwwl", [this](const Given& g) { return send({g.w(0), g.w(1), g.w(2), g.l(3)}); });
        add("USER.53", "DestroyWindow", "w", [this](const Given& g) {
            destroy(g.w(0));
            return 1u;
        });
        add("USER.47", "IsWindow", "w", [this](const Given& g) { return windows_.contains(g.w(0)) ? 1u : 0u; });
        add("USER.39", "BeginPaint", "wp", [this](const Given& g) {
            if (const auto it = windows_.find(g.w(0)); it != windows_.end()) it->second.is_dirty = false;
            const std::array<std::uint16_t, 6> paint = {0x3333, 1, 0, 0, 300, 200};
            for (std::uint32_t i = 0; i < 16; ++i) m_.set_word(g.p(1).linear() + i * 2, i < paint.size() ? paint[i] : std::uint16_t{0});
            return 0x3333u;
        });
        add("USER.40", "EndPaint", "wp", [](const Given&) { return 1u; });
        add("USER.66", "GetDC", "w", [](const Given&) { return 0x3333u; });
        add("USER.68", "ReleaseDC", "ww", [](const Given&) { return 1u; });
        add("USER.125", "InvalidateRect", "wpw", [this](const Given& g) {
            if (const auto it = windows_.find(g.w(0)); it != windows_.end()) it->second.is_dirty = true;
            return 0u;
        });
        add("USER.33", "GetClientRect", "wp", [this](const Given& g) {
            const std::array<std::uint16_t, 4> rectangle = {0, 0, 300, 200};
            for (std::uint32_t i = 0; i < 4; ++i) m_.set_word(g.p(1).linear() + i * 2, rectangle[i]);
            return 0u;
        });
        add("USER.10", "SetTimer", "wwwp", [this](const Given& g) {
            timers_.emplace_back(g.w(0), g.w(1));
            return std::uint32_t{g.w(1)};
        });
        add("USER.12", "KillTimer", "ww", [this](const Given& g) { return std::erase(timers_, std::pair{g.w(0), g.w(1)}) != 0 ? 1u : 0u; });
        add("USER.37", "SetWindowText", "ws", [this](const Given& g) {
            windows_[g.w(0)].title = g.s(1);
            say("title " + g.s(1));
            return 0u;
        });
        for (const char* key : {"USER.133", "USER.135"}) add(key, "GetWindowLong", "ww", [this](const Given& g) { return windows_[g.w(0)].words[static_cast<std::int16_t>(g.w(1))]; });
        add("USER.134", "SetWindowWord", "www", [this](const Given& g) { return std::exchange(windows_[g.w(0)].words[static_cast<std::int16_t>(g.w(1))], std::uint32_t{g.w(2)}); });
        add("USER.136", "SetWindowLong", "wwl", [this](const Given& g) { return std::exchange(windows_[g.w(0)].words[static_cast<std::int16_t>(g.w(1))], g.l(2)); });
        add("USER.179", "GetSystemMetrics", "w", [](const Given& g) { return g.w(0) == 0 ? 640u : g.w(0) == 1 ? 480u : 0u; });
        add("GDI.33", "TextOut", "wwwsw", [this](const Given& g) {
            say(std::format("text {} {}: {}", g.w(1), g.w(2), g.s(3).substr(0, g.w(4))));
            return 1u;
        });
        add("GDI.87", "GetStockObject", "w", [](const Given& g) { return 0x4000u + g.w(0); });
    }

    std::uint16_t flags() const { return m_.has_coprocessor ? 0x0415 : 0x0015; }   // protected mode, 386, standard mode; a coprocessor
    Machine16& m_;
    std::string command_line_;
    std::vector<std::unique_ptr<Module>> modules_;
    std::vector<Module*> loaded_;            // as Windows starts them: a library after those that it needs itself
    const Module* task_ = nullptr;
    std::uint16_t prefix_ = 0;
    std::map<std::string, unsigned> gates_;
    std::vector<std::string> gate_names_;
    std::map<std::string, Function> functions_;
    std::map<std::uint16_t, NearHeap> heaps_;
    std::map<std::string, Class> classes_;
    std::map<std::uint16_t, Window> windows_;
    unsigned windows_made_ = 0;
    std::deque<Message> queue_;
    std::optional<std::uint16_t> quits_;
    std::vector<std::pair<std::uint16_t, std::uint16_t>> timers_;
    std::uint32_t ticks_ = 0;
};

}  // namespace

void run_windows_program(Machine16& machine, const Bytes& exe, const std::filesystem::path& path, std::string_view command_line) { Windows16(machine, command_line).run(exe, path); }

}  // namespace cb::build::compare
