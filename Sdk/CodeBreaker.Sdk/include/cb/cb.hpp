// cb/cb.hpp -- the CodeBreaker SDK for C++: the C interface (cb.h, binary.h, disasm.h, decompile.h, judge.h, l2.h, translate.h,
// emulate.h) with RAII handles, std::string_view and std::span, and errors as exceptions. Header only, C++20; it adds nothing to a call
// but the check of its status.
//
//     cb::sdk::Session session;                                     // cb_init ... cb_shutdown
//     cb::sdk::Binary binary = cb::sdk::Binary::open("lz32.dll");
//     for (const cb_section& s : binary.sections()) std::cout << s.name << "\n";
//     std::cout << binary.function("LZCopy").decompile().view();
//     for (const cb_instruction& i : cb::sdk::disasm("z80", bytes, 0x0000)) ...
//     cb::sdk::L2Doc doc = cb::sdk::L2Doc::open(binary.function("LZCopy"));    // its L2 tree: doc.root().kind(), .children() ...
//     cb::sdk::Cpu z80 = cb::sdk::Cpu::create("z80");                          // the one emulator: load, run, registers
//
// A call that fails throws cb::sdk::Error, with the status and cb_last_error()'s message.
#ifndef CB_CB_HPP
#define CB_CB_HPP

#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "cb/binary.h"
#include "cb/cb.h"
#include "cb/decompile.h"
#include "cb/disasm.h"
#include "cb/emulate.h"
#include "cb/judge.h"
#include "cb/l2.h"
#include "cb/translate.h"

namespace cb::sdk {

// A failed call: its status, and what the library said.
class Error : public std::runtime_error {
public:
    Error(cb_status status, const char* message) : std::runtime_error(message), status_(status) {}
    cb_status status() const noexcept { return status_; }

private:
    cb_status status_;
};

// Throws Error for any status but CB_OK.
inline void check(cb_status status) {
    if (status != CB_OK) throw Error(status, cb_last_error());
}

// The library's version, and whether it is one this program's headers work with (same major, minor at least the headers').
inline std::uint32_t version() noexcept { return cb_version(); }
inline std::string_view version_text() noexcept { return cb_version_string(); }
inline bool compatible() noexcept {
    const std::uint32_t v = cb_version();
    return (v >> 16) == CB_SDK_VERSION_MAJOR && ((v >> 8) & 0xFF) >= CB_SDK_VERSION_MINOR;
}

// cb_init on construction, cb_shutdown on destruction.
class Session {
public:
    struct Options {
        std::string data_root;   // empty: the default (cb_init_options)
        std::string state_dir;
    };
    Session() { check(cb_init(nullptr)); }
    explicit Session(const Options& options) {
        cb_init_options o = CB_INIT_OPTIONS_INIT;
        o.data_root = options.data_root.empty() ? nullptr : options.data_root.c_str();
        o.state_dir = options.state_dir.empty() ? nullptr : options.state_dir.c_str();
        check(cb_init(&o));
    }
    ~Session() { cb_shutdown(); }
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;
};

// Text the library made: owns a cb_string, frees it on destruction.
class String {
public:
    String() = default;
    ~String() { cb_string_free(&s_); }
    String(String&& other) noexcept : s_(std::exchange(other.s_, cb_string{nullptr, 0})) {}
    String& operator=(String&& other) noexcept {
        if (this != &other) {
            cb_string_free(&s_);
            s_ = std::exchange(other.s_, cb_string{nullptr, 0});
        }
        return *this;
    }
    String(const String&) = delete;
    String& operator=(const String&) = delete;

    std::string_view view() const noexcept { return s_.data ? std::string_view(s_.data, s_.size) : std::string_view(); }
    operator std::string_view() const noexcept { return view(); }
    std::string str() const { return std::string(view()); }
    const char* c_str() const noexcept { return s_.data ? s_.data : ""; }
    std::size_t size() const noexcept { return s_.size; }
    // The cb_string a C call fills (what it held is freed first).
    cb_string* out() noexcept {
        cb_string_free(&s_);
        return &s_;
    }

private:
    cb_string s_{nullptr, 0};
};

// A cancel token: cb_cancel_create on construction, cb_cancel_free on destruction. work() is a cb_work that carries it.
class Cancel {
public:
    Cancel() { check(cb_cancel_create(&c_)); }
    ~Cancel() { cb_cancel_free(c_); }
    Cancel(const Cancel&) = delete;
    Cancel& operator=(const Cancel&) = delete;
    void request() noexcept { cb_cancel_request(c_); }
    bool requested() const noexcept { return cb_cancel_requested(c_) != 0; }
    cb_cancel* get() const noexcept { return c_; }
    cb_work work(cb_progress_fn progress = nullptr, void* user = nullptr) const noexcept {
        cb_work w = CB_WORK_INIT;
        w.progress = progress;
        w.user = user;
        w.cancel = c_;
        return w;
    }

private:
    cb_cancel* c_ = nullptr;
};

// An address as text: "0x10001000", "3:01a4" ...
inline std::string address_text(const cb_address& address) {
    char buffer[32];
    check(cb_address_format(&address, buffer, sizeof buffer, nullptr));
    return buffer;
}

inline cb_address linear(std::uint64_t address) noexcept { return cb_address{address, 0, CB_ADDRESS_LINEAR}; }

// One function of a binary (a view: the binary owns it).
class Function {
public:
    Function() = default;
    explicit Function(const cb_function* f) noexcept : f_(f) {}
    std::string_view name() const noexcept { return cb_function_name(f_); }
    cb_address address() const noexcept { return cb_function_address(f_); }
    const cb_function* get() const noexcept { return f_; }
    explicit operator bool() const noexcept { return f_ != nullptr; }
    // The function as C.
    String decompile(const cb_decompile_options* options = nullptr) const {
        String c;
        check(cb_function_decompile(f_, options, c.out()));
        return c;
    }
    // What the judge said of it (its module is judged first when its binary has not been).
    cb_verdict verdict(const cb_judge_options* options = nullptr) const {
        cb_verdict v{};
        check(cb_function_verdict(f_, options, &v));
        return v;
    }

private:
    const cb_function* f_ = nullptr;
};

// An open binary: cb_binary_open on open(), cb_binary_close on destruction.
class Binary {
public:
    static Binary open(const std::string& path) {
        cb_binary* b = nullptr;
        check(cb_binary_open(path.c_str(), &b));
        return Binary(b);
    }
    // A file that is in memory (the bytes are copied); `name` is its file name.
    static Binary open_memory(std::span<const std::uint8_t> bytes, const std::string& name) {
        cb_binary* b = nullptr;
        check(cb_binary_open_memory(bytes.data(), bytes.size(), name.c_str(), &b));
        return Binary(b);
    }
    Binary() = default;
    ~Binary() { cb_binary_close(b_); }
    Binary(Binary&& other) noexcept : b_(std::exchange(other.b_, nullptr)) {}
    Binary& operator=(Binary&& other) noexcept {
        if (this != &other) {
            cb_binary_close(b_);
            b_ = std::exchange(other.b_, nullptr);
        }
        return *this;
    }
    Binary(const Binary&) = delete;
    Binary& operator=(const Binary&) = delete;

    cb_binary* get() const noexcept { return b_; }
    std::string_view path() const noexcept { return cb_binary_path(b_); }
    std::string_view format() const noexcept { return cb_binary_format(b_); }
    std::string_view kind() const noexcept { return cb_binary_kind(b_); }
    std::string_view arch() const noexcept { return cb_binary_arch(b_); }
    std::uint64_t size() const noexcept { return cb_binary_size(b_); }
    std::uint64_t image_base() const noexcept { return cb_binary_image_base(b_); }
    cb_address entry() const noexcept { return cb_binary_entry(b_); }

    std::span<const cb_section> sections() const noexcept {
        std::size_t n = 0;
        const cb_section* p = cb_binary_sections(b_, &n);
        return {p, n};
    }
    std::span<const cb_import> imports() const noexcept {
        std::size_t n = 0;
        const cb_import* p = cb_binary_imports(b_, &n);
        return {p, n};
    }
    std::span<const cb_export> exports() const noexcept {
        std::size_t n = 0;
        const cb_export* p = cb_binary_exports(b_, &n);
        return {p, n};
    }
    std::span<const cb_resource> resources() const noexcept {
        std::size_t n = 0;
        const cb_resource* p = cb_binary_resources(b_, &n);
        return {p, n};
    }
    std::span<const cb_symbol> symbols() const noexcept {
        std::size_t n = 0;
        const cb_symbol* p = cb_binary_symbols(b_, &n);
        return {p, n};
    }
    // Finds the functions by reading the code; returns how many it added.
    std::size_t analyze(const cb_work* work = nullptr) {
        std::size_t found = 0;
        check(cb_binary_analyze(b_, work, &found));
        return found;
    }

    // The functions the binary names, as a range of Function.
    class Functions {
    public:
        class iterator {
        public:
            using iterator_category = std::forward_iterator_tag;
            using value_type = Function;
            using difference_type = std::ptrdiff_t;
            iterator() = default;
            iterator(const cb_binary* b, std::size_t i) noexcept : b_(b), i_(i) {}
            Function operator*() const noexcept { return Function(cb_binary_function(b_, i_)); }
            iterator& operator++() noexcept {
                ++i_;
                return *this;
            }
            iterator operator++(int) noexcept {
                iterator was = *this;
                ++i_;
                return was;
            }
            bool operator==(const iterator& other) const noexcept { return i_ == other.i_; }

        private:
            const cb_binary* b_ = nullptr;
            std::size_t i_ = 0;
        };
        explicit Functions(const cb_binary* b) noexcept : b_(b) {}
        iterator begin() const noexcept { return {b_, 0}; }
        iterator end() const noexcept { return {b_, size()}; }
        std::size_t size() const noexcept { return cb_binary_function_count(b_); }
        Function operator[](std::size_t i) const noexcept { return Function(cb_binary_function(b_, i)); }

    private:
        const cb_binary* b_;
    };
    Functions functions() const noexcept { return Functions(b_); }

    // The function with this name; Error (CB_ERROR_NOT_FOUND) when there is none.
    Function function(const std::string& name) const {
        const cb_function* f = nullptr;
        check(cb_binary_function_find(b_, name.c_str(), &f));
        return Function(f);
    }
    // The function at an address (made when the binary names none there).
    Function function_at(const cb_address& address) {
        const cb_function* f = nullptr;
        check(cb_binary_function_at(b_, address, &f));
        return Function(f);
    }

    // Every function as one .c file.
    String decompile(cb_module_info* info = nullptr, const cb_decompile_options* options = nullptr) {
        String c;
        check(cb_module_decompile(b_, options, c.out(), info));
        return c;
    }

    // Every function judged (or what the store kept of it): the module's tally.
    cb_judge_info judge(const cb_judge_options* options = nullptr) {
        cb_judge_info info{};
        check(cb_module_judge(b_, options, &info));
        return info;
    }

private:
    explicit Binary(cb_binary* b) noexcept : b_(b) {}
    cb_binary* b_ = nullptr;
};

// The instructions of one cb_disasm call: a range of cb_instruction, freed on destruction.
class Instructions {
public:
    Instructions() = default;
    explicit Instructions(cb_instructions* p) noexcept : p_(p) {}
    ~Instructions() { cb_instructions_free(p_); }
    Instructions(Instructions&& other) noexcept : p_(std::exchange(other.p_, nullptr)) {}
    Instructions& operator=(Instructions&& other) noexcept {
        if (this != &other) {
            cb_instructions_free(p_);
            p_ = std::exchange(other.p_, nullptr);
        }
        return *this;
    }
    Instructions(const Instructions&) = delete;
    Instructions& operator=(const Instructions&) = delete;

    std::span<const cb_instruction> view() const noexcept {
        std::size_t n = 0;
        const cb_instruction* p = cb_instructions_data(p_, &n);
        return {p, n};
    }
    const cb_instruction* begin() const noexcept { return view().data(); }
    const cb_instruction* end() const noexcept { return view().data() + view().size(); }
    std::size_t size() const noexcept { return view().size(); }
    const cb_instruction& operator[](std::size_t i) const noexcept { return view()[i]; }

private:
    cb_instructions* p_ = nullptr;
};

// `count` instructions (0: all) of `code` for processor `arch`, the first at `address`.
inline Instructions disasm(const std::string& arch, std::span<const std::uint8_t> code, std::uint64_t address, std::size_t count = 0) {
    cb_instructions* p = nullptr;
    check(cb_disasm(arch.c_str(), code.data(), code.size(), address, count, &p));
    return Instructions(p);
}

// Every processor CodeBreaker knows, and one by name.
inline std::span<const cb_arch> archs() noexcept {
    std::size_t n = 0;
    const cb_arch* p = cb_arch_list(&n);
    return {p, n};
}
inline const cb_arch& arch(const std::string& name) {
    const cb_arch* a = nullptr;
    check(cb_arch_find(name.c_str(), &a));
    return *a;
}

// Whether the decompiler can run; Error says what is missing.
inline void check_decompiler() { check(cb_decompiler_check()); }

// ---- l2.h -------------------------------------------------------------------------------------------------------------------

// One node of an L2 document (a view: the document owns it).
class L2Node {
public:
    L2Node() = default;
    explicit L2Node(const cb_l2_node* n) noexcept : n_(n) {}
    const cb_l2_node* get() const noexcept { return n_; }
    explicit operator bool() const noexcept { return n_ != nullptr; }
    std::string_view kind() const noexcept { return cb_l2_node_kind(n_); }
    cb_l2_category category() const noexcept { return cb_l2_node_category(n_); }
    std::string_view name() const noexcept { return cb_l2_node_name(n_); }
    std::string_view type() const noexcept { return cb_l2_node_type(n_); }
    std::uint32_t line() const noexcept { return cb_l2_node_line(n_); }
    std::size_t size() const noexcept { return cb_l2_node_child_count(n_); }
    L2Node operator[](std::size_t i) const noexcept { return L2Node(cb_l2_node_child(n_, i)); }

    // The nodes it holds, as a range of L2Node.
    class Children {
    public:
        class iterator {
        public:
            using iterator_category = std::forward_iterator_tag;
            using value_type = L2Node;
            using difference_type = std::ptrdiff_t;
            iterator() = default;
            iterator(const cb_l2_node* n, std::size_t i) noexcept : n_(n), i_(i) {}
            L2Node operator*() const noexcept { return L2Node(cb_l2_node_child(n_, i_)); }
            iterator& operator++() noexcept {
                ++i_;
                return *this;
            }
            iterator operator++(int) noexcept {
                iterator was = *this;
                ++i_;
                return was;
            }
            bool operator==(const iterator& other) const noexcept { return i_ == other.i_; }

        private:
            const cb_l2_node* n_ = nullptr;
            std::size_t i_ = 0;
        };
        explicit Children(const cb_l2_node* n) noexcept : n_(n) {}
        iterator begin() const noexcept { return {n_, 0}; }
        iterator end() const noexcept { return {n_, cb_l2_node_child_count(n_)}; }

    private:
        const cb_l2_node* n_;
    };
    Children children() const noexcept { return Children(n_); }

private:
    const cb_l2_node* n_ = nullptr;
};

// An L2 document: cb_l2_open_function or cb_l2_read, cb_l2_free on destruction.
class L2Doc {
public:
    // The document the decompiler made of a function (a 32-bit x86 PE's).
    static L2Doc open(const Function& function, const cb_work* work = nullptr) {
        cb_l2_doc* d = nullptr;
        check(cb_l2_open_function(function.get(), work, &d));
        return L2Doc(d);
    }
    // A document from its JSON text.
    static L2Doc read(std::string_view json) {
        cb_l2_doc* d = nullptr;
        check(cb_l2_read(json.data(), json.size(), &d));
        return L2Doc(d);
    }
    L2Doc() = default;
    ~L2Doc() { cb_l2_free(d_); }
    L2Doc(L2Doc&& other) noexcept : d_(std::exchange(other.d_, nullptr)) {}
    L2Doc& operator=(L2Doc&& other) noexcept {
        if (this != &other) {
            cb_l2_free(d_);
            d_ = std::exchange(other.d_, nullptr);
        }
        return *this;
    }
    L2Doc(const L2Doc&) = delete;
    L2Doc& operator=(const L2Doc&) = delete;

    cb_l2_doc* get() const noexcept { return d_; }
    L2Node root() const noexcept { return L2Node(cb_l2_root(d_)); }
    // The document, or one node of it and what is under it, as L2 JSON.
    String write(L2Node node = {}) const {
        String s;
        check(cb_l2_write(d_, node.get(), s.out()));
        return s;
    }

private:
    explicit L2Doc(cb_l2_doc* d) noexcept : d_(d) {}
    cb_l2_doc* d_ = nullptr;
};

// ---- translate.h ------------------------------------------------------------------------------------------------------------

inline std::span<const cb_language> languages() noexcept {
    std::size_t n = 0;
    const cb_language* p = cb_language_list(&n);
    return {p, n};
}
inline std::span<const cb_translate_path> translate_paths() noexcept {
    std::size_t n = 0;
    const cb_translate_path* p = cb_translate_path_list(&n);
    return {p, n};
}

// What a translation did: cb_translation_free on destruction.
class Translation {
public:
    Translation() = default;
    explicit Translation(cb_translation* t) noexcept : t_(t) {}
    ~Translation() { cb_translation_free(t_); }
    Translation(Translation&& other) noexcept : t_(std::exchange(other.t_, nullptr)) {}
    Translation& operator=(Translation&& other) noexcept {
        if (this != &other) {
            cb_translation_free(t_);
            t_ = std::exchange(other.t_, nullptr);
        }
        return *this;
    }
    Translation(const Translation&) = delete;
    Translation& operator=(const Translation&) = delete;

    cb_translation_verdict_kind verdict() const noexcept { return cb_translation_verdict(t_); }
    bool agrees() const noexcept { return verdict() == CB_TRANSLATION_AGREES; }
    std::string_view detail() const noexcept { return cb_translation_detail(t_); }
    std::string_view checked() const noexcept { return cb_translation_checked(t_); }
    std::vector<std::string_view> files() const {
        std::size_t n = 0;
        const char* const* p = cb_translation_files(t_, &n);
        return p == nullptr ? std::vector<std::string_view>() : std::vector<std::string_view>(p, p + n);
    }

private:
    cb_translation* t_ = nullptr;
};

// Translate `input` into language `to`, written into `out_dir` when it agrees.
inline Translation translate(const std::string& input, const std::string& to, const std::string& out_dir, const cb_translate_options* options = nullptr) {
    cb_translation* t = nullptr;
    check(cb_file_translate(input.c_str(), to.c_str(), out_dir.c_str(), options, &t));
    return Translation(t);
}

// ---- emulate.h --------------------------------------------------------------------------------------------------------------

// An emulated processor: cb_cpu_create on create(), cb_cpu_free on destruction.
class Cpu {
public:
    static Cpu create(const std::string& arch) {
        cb_cpu* c = nullptr;
        check(cb_cpu_create(arch.c_str(), &c));
        return Cpu(c);
    }
    Cpu() = default;
    ~Cpu() { cb_cpu_free(c_); }
    Cpu(Cpu&& other) noexcept : c_(std::exchange(other.c_, nullptr)) {}
    Cpu& operator=(Cpu&& other) noexcept {
        if (this != &other) {
            cb_cpu_free(c_);
            c_ = std::exchange(other.c_, nullptr);
        }
        return *this;
    }
    Cpu(const Cpu&) = delete;
    Cpu& operator=(const Cpu&) = delete;

    cb_cpu* get() const noexcept { return c_; }
    std::string_view arch() const noexcept { return cb_cpu_arch(c_); }
    void load(std::uint64_t address, std::span<const std::uint8_t> bytes) { check(cb_cpu_load(c_, address, bytes.data(), bytes.size())); }
    void read(std::uint64_t address, std::span<std::uint8_t> out) const { check(cb_cpu_read(c_, address, out.data(), out.size())); }
    std::vector<std::uint8_t> read(std::uint64_t address, std::size_t size) const {
        std::vector<std::uint8_t> out(size);
        read(address, std::span<std::uint8_t>(out));
        return out;
    }
    std::span<const cb_register> registers() const noexcept {
        std::size_t n = 0;
        const cb_register* p = cb_cpu_registers(c_, &n);
        return {p, n};
    }
    std::uint64_t reg(const char* name) const {
        std::uint64_t v = 0;
        check(cb_cpu_reg_get(c_, name, &v));
        return v;
    }
    void set_reg(const char* name, std::uint64_t value) { check(cb_cpu_reg_set(c_, name, value)); }
    std::uint64_t pc() const noexcept { return cb_cpu_pc(c_); }
    void set_pc(std::uint64_t pc) { check(cb_cpu_set_pc(c_, pc)); }
    std::uint64_t steps() const noexcept { return cb_cpu_steps(c_); }
    cb_cpu_stop step() {
        cb_cpu_stop stop = CB_CPU_RAN;
        check(cb_cpu_step(c_, &stop));
        return stop;
    }
    cb_cpu_run_result run(std::uint64_t max_steps, std::optional<std::uint64_t> until = std::nullopt) {
        cb_cpu_run_result r{};
        check(cb_cpu_run(c_, max_steps, until ? &*until : nullptr, &r));
        return r;
    }
    void trace(cb_cpu_trace_fn fn, void* user = nullptr) { check(cb_cpu_trace(c_, fn, user)); }
    void watch_writes(cb_cpu_write_fn fn, void* user = nullptr) { check(cb_cpu_watch_writes(c_, fn, user)); }

private:
    explicit Cpu(cb_cpu* c) noexcept : c_(c) {}
    cb_cpu* c_ = nullptr;
};

}  // namespace cb::sdk

#endif
