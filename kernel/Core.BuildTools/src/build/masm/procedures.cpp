// PROC with its parameters and variables, INVOKE, and .IF with its like: each is written out as the plain lines that it stands for.
#include <algorithm>
#include <format>
#include <utility>

#include "build/masm/assembler.hpp"
#include "build/masm/instructions.hpp"
#include "build/masm/registers.hpp"

namespace cb::build::own_masm {

namespace {

using Kind = Value::Kind;

const Type kNear{.kind = Type::Kind::Code, .name = "near"};
const Type kFar16{.kind = Type::Kind::Code, .name = "far", .distance = Distance::Far16};
const Type kFar32{.kind = Type::Kind::Code, .name = "far", .distance = Distance::Far32};

// Who takes the arguments off the stack, and in which order they are pushed.
bool is_cleaned_by_callee(Convention c) { return c == Convention::StdCall || c == Convention::Pascal || c == Convention::Fortran || c == Convention::Basic; }
bool is_pushed_forwards(Convention c) { return c == Convention::Pascal || c == Convention::Fortran || c == Convention::Basic; }

// `a, b[c, d], "e,f"`
std::vector<std::string> arguments_at_commas(std::string_view list) {
    std::vector<std::string> out;
    int depth = 0;
    std::size_t from = 0;
    if (trimmed(list).empty()) return out;
    for (std::size_t i = 0; i <= list.size(); ++i) {
        if (i == list.size() || (list[i] == ',' && depth == 0)) {
            out.emplace_back(trimmed(list.substr(from, i - from)));
            from = i + 1;
        } else if (list[i] == '"' || list[i] == '\'') i = end_of_quoted(list, i) - 1;
        else if (list[i] == '(' || list[i] == '[' || list[i] == '<') ++depth;
        else if (list[i] == ')' || list[i] == ']' || list[i] == '>') --depth;
    }
    return out;
}

}  // namespace

// ---- PROC

Prototype Assembler::read_prototype(Cursor& c, bool, Symbol*) {
    Prototype p;
    p.convention = language_;
    p.distance = usual_distance();
    for (bool goes_on = true; goes_on;) goes_on = takes_distance(c, p.distance) || takes_language(c, p.convention);
    c.take_mark(",");
    while (!c.is_end()) {
        Prototype::Parameter one;
        if (!c.is_mark(":")) one.name = c.take().text;
        if (c.take_mark(":")) {
            if (!c.take_name("vararg")) {
                one.type = take_type(c);
                if (one.type == nullptr) throw Fault{2008, c.peek().text};
            }
        } else {
            one.type = basic_types_.find(is_wide() ? "dword" : "word")->second;
        }
        p.parameters.push_back(std::move(one));
        if (!c.take_mark(",")) break;
    }
    return p;
}

void Assembler::prototype_statement(const std::string& name, Cursor& c) {
    auto type = std::make_shared<Type>();
    type->kind = Type::Kind::Procedure;
    if (const Type* const known = c.peek().kind == Word::Kind::Name ? type_named(c.peek().text) : nullptr; known != nullptr && known->kind == Type::Kind::Procedure) {
        c.take();
        type->prototype = known->prototype;
    } else {
        type->prototype = read_prototype(c, true, nullptr);
    }
    Symbol& s = symbol(name);
    s.prototype = type;
    s.prototype_pass = pass_;
    s.convention = type->prototype.convention;
    std::uint32_t bytes = 0;
    const std::uint32_t word = is_wide() ? 4 : 2;
    for (const auto& p : type->prototype.parameters)
        if (p.type != nullptr) bytes += (std::max(p.type->size, 1u) + word - 1) / word * word;
    s.parameter_bytes = bytes;
    if (s.pass == pass_ && s.kind != Symbol::Kind::None) return;
    if (s.kind == Symbol::Kind::Label && s.pass == pass_ - 1) return;       // (it comes later in this file)
    s.kind = Symbol::Kind::External;
    spell(s, name, Symbol::Spelling::Declared);
    s.pass = pass_;
    s.is_soft = true;
    s.segment = nullptr;
    const Distance d = type->prototype.distance;
    s.type = d == Distance::Far16 ? &kFar16 : d == Distance::Far32 ? &kFar32 : &kNear;
}

void Assembler::procedure_statement(const std::string& name, Cursor& c) {
    Procedure p;
    p.name = name;
    p.key = key(name);
    p.distance = usual_distance();
    p.convention = language_;
    bool is_public = !are_procedures_private_ && (!settings_.is_for_builds || language_ != Convention::None), is_said_public = false, is_said_private = false, is_export = false;
    for (;;) {
        if (takes_distance(c, p.distance) || takes_language(c, p.convention)) continue;
        if (c.take_name("public")) is_public = is_said_public = true;
        else if (c.take_name("private")) is_said_private = true;
        else if (c.take_name("export")) is_public = is_said_public = is_export = true;
        else if (c.take_mark("<")) {        // arguments of the prologue
            while (!c.is_end() && !c.take_mark(">"))
                if (const std::string how = c.take().small; how == "loadds") p.loads_ds = p.wants_frame = true;
                else if (how == "forceframe") p.wants_frame = true;
        } else break;
    }
    if (c.take_name("uses"))
        while (c.peek().kind == Word::Kind::Name && !c.is_mark(":", 1)) p.saved.push_back(c.take().small);
    if (is_export && !is_wide() && !is_far(p.distance)) throw Fault{2145, name};
    c.take_mark(",");
    while (!c.is_end()) {
        Prototype::Parameter one;
        one.name = c.take().text;
        if (c.take_mark(":")) {
            if (!c.take_name("vararg")) {
                one.type = take_type(c);
                if (one.type == nullptr) throw Fault{2008, c.peek().text};
            }
        } else {
            one.type = basic_types_.find(is_wide() ? "dword" : "word")->second;
        }
        p.parameters.push_back(std::move(one));
        if (!c.take_mark(",")) break;
    }
    const Type* const type = p.distance == Distance::Far16 ? &kFar16 : p.distance == Distance::Far32 ? &kFar32 : &kNear;
    end_run();
    define_label(name, type, 1, false);
    Symbol& s = symbol(name);
    spell(s, name, Symbol::Spelling::Procedure);
    s.is_procedure = true;
    s.is_private = is_said_private;
    s.first_instruction = 0;
    if (settings_.is_coff && settings_.has_lines) code_ranges_.push_back({&s, nullptr, file_source().file, file_source().line});
    if (p.convention != Convention::None) s.convention = p.convention;
    if (is_510_ && !is_said_public && p.convention == Convention::None) is_public = false;
    if (is_public && !is_said_private) {
        s.is_public = true;
        if (!is_among(publics_, &s)) publics_.push_back(&s);
    }
    if (is_export) exports_.push_back(&s);
    const std::uint32_t word = is_wide() ? 4 : 2;
    for (const auto& one : p.parameters)
        if (one.type != nullptr) p.parameter_bytes += (std::max(one.type->size, 1u) + word - 1) / word * word;
    s.parameter_bytes = p.parameter_bytes;
    auto prototype = std::make_shared<Type>();
    prototype->kind = Type::Kind::Procedure;
    prototype->prototype = {p.distance, p.convention, p.parameters};
    s.prototype = std::move(prototype);
    s.prototype_pass = pass_;
    p.is_begun = p.parameters.empty() && p.saved.empty() && !p.loads_ds && !p.wants_frame;
    p.line = file_source().line;
    p.file = file_source().file;
    const bool is_refused = procedure_ && !(procedure_->is_plain() && p.is_plain());
    if (procedure_) {
        procedure_->has_inner = true;
        outer_procedures_.push_back(std::move(*procedure_));
    }
    procedure_ = std::move(p);

    // The parameters' places: above the saved BP and the way back.
    const std::uint32_t back = (is_far(procedure_->distance) ? 2 : 1) * (own_masm::is_wide(procedure_->distance) || is_wide() ? 4u : 2u);
    std::uint32_t at = word + back;
    const auto place = [&](const Prototype::Parameter& one) {
        refuse_known(one.name);
        Symbol& local = symbol(one.name, true);
        local.kind = Symbol::Kind::Local;
        local.pass = pass_;
        local.name = one.name;
        local.type = one.type != nullptr ? one.type : basic_types_.find(is_wide() ? "dword" : "word")->second;
        local.value = at;
        local.count = local.first_count = 1;
        at += (std::max(local.type->size, 1u) + word - 1) / word * word;
    };
    const std::vector<Prototype::Parameter>& all = procedure_->parameters;
    if (is_pushed_forwards(procedure_->convention)) std::for_each(all.rbegin(), all.rend(), place);
    else std::for_each(all.begin(), all.end(), place);
    if (is_refused) throw Fault{2144, ""};      // (it is open all the same: its ENDP comes)
}

void Assembler::local_statement(Cursor& c) {
    Procedure& p = *procedure_;
    if (p.has_code || p.has_inner || !outer_procedures_.empty()) throw Fault{2012, ""};
    p.is_begun = false;
    const std::uint32_t word = is_wide() ? 4 : 2;
    do {
        const std::string name = c.take().text;
        std::uint32_t count = 1;
        if (c.take_mark("[")) {
            count = static_cast<std::uint32_t>(number(c));
            if (!c.take_mark("]")) throw Fault{2008, c.peek().text};
        }
        const Type* type = basic_types_.find(is_wide() ? "dword" : "word")->second;
        if (c.take_mark(":")) {
            type = take_type(c);
            if (type == nullptr) throw Fault{2008, c.peek().text};
        }
        refuse_known(name);
        Symbol& s = symbol(name, true);
        s.kind = Symbol::Kind::Local;
        s.pass = pass_;
        s.name = name;
        s.type = type;
        s.count = s.first_count = count;
        // (a structure's place goes by its size: by its lowest bits, and three bytes stand like four)
        const std::uint32_t rest = type->size % word;
        const std::uint32_t of_structure = settings_.is_for_builds ? type->alignment : rest == 0 || rest == 3 ? word : rest;
        const std::uint32_t to = std::min(word, std::max(1u, type->is_structure() ? of_structure : type->size));
        p.local_bytes = (p.local_bytes + count * type->size + to - 1) / to * to;
        s.value = -static_cast<std::int64_t>(p.local_bytes);
    } while (c.take_mark(","));
}

void Assembler::code_begins() {
    if (!procedure_) return;
    procedure_->has_code = true;
    if (!procedure_->is_begun) begin_procedure();
}

// A line that makes the frame or takes it down. One of 32 bits stands also where an older processor was named behind .MODEL.
void Assembler::write_of_frame(const std::string& line) {
    if (!is_wide() || cpu_ >= 3) return write(line);
    const struct Raised {
        explicit Raised(Assembler& in) : of(in), cpu(std::exchange(in.cpu_, 3)) { of.encoder_->set_processor(3, true); }
        ~Raised() {
            of.cpu_ = cpu;
            of.encoder_->set_processor(cpu, of.is_privileged_ || cpu == 0);
        }
        Raised(const Raised&) = delete;
        Raised& operator=(const Raised&) = delete;
        Assembler& of;
        int cpu;
    } raised(*this);
    write(line);
}

// What stands before the procedure's first instruction.
void Assembler::begin_procedure() {
    Procedure& p = *procedure_;
    p.is_begun = true;
    if (has_no_prologue_) return;
    const std::size_t listed = listing_ ? listing_->count() : 0;
    const bool wide = is_wide();
    const std::uint32_t word = wide ? 4 : 2;
    const char* const bp = wide ? "ebp" : "bp";
    const char* const sp = wide ? "esp" : "sp";
    is_before_first_ = true;
    p.has_frame = !p.parameters.empty() || p.local_bytes != 0 || (p.wants_frame && !settings_.is_for_builds);
    if (p.has_frame) {
        write_of_frame(std::format("push {}", bp));
        write_of_frame(std::format("mov {}, {}", bp, sp));
        // (ADD of a negative number: MASM 6.1's way)
        if (p.local_bytes != 0) write_of_frame(std::format("add {}, -{}", sp, (p.local_bytes + word - 1) / word * word));
    }
    if (p.loads_ds) {
        write("push ds");
        write("mov ax, DGROUP");
        write("mov ds, ax");
    }
    for (const std::string& reg : p.saved) write("push " + reg);
    is_before_first_ = false;
    if (Symbol& s = symbol(p.name); s.segment != nullptr) s.first_instruction = s.segment->at - static_cast<std::uint32_t>(s.value);
    if (listing_) listing_->put_before(listed);     // (they stand before the instruction that is the first of the source's)
}

// RET in a procedure with a frame takes it down. True: it is written.
bool Assembler::return_statement(const std::string& small, Cursor& c) {
    const bool wide = here().is_32;
    const auto put = [&](std::initializer_list<int> bytes) {
        for (const int b : bytes) {
            const auto byte = static_cast<std::uint8_t>(b);
            put_bytes(std::span(&byte, 1));
        }
    };
    if (small == "iret" || small == "iretd") {
        if (!c.is_end()) throw Fault{2008, c.peek().text};
        if ((small == "iretd") != wide) put({0x66});
        put({0xCF});
        return true;
    }
    std::int64_t taken = -1;
    if (!c.is_end()) taken = number(c);
    if (!c.is_end()) throw Fault{2008, c.peek().text};
    bool is_far_one = small == "retf" || (small == "ret" && procedure_ && is_far(procedure_->distance));
    std::optional<Listed> listed;           // (RET itself is one of the lines written here, when there are others)
    if (small == "ret" && procedure_ && !has_no_epilogue_) {
        const Procedure& p = *procedure_;
        for (auto reg = p.saved.rbegin(); reg != p.saved.rend(); ++reg) write("pop " + *reg);
        if (p.loads_ds) write("pop ds");
        if (p.has_frame) {
            if (wide || cpu_ == 2 || cpu_ >= 5) {       // (ML does not use it on the 186, 386 and 486)
                write_of_frame("leave");
            } else {
                if (p.local_bytes != 0) write("mov sp, bp");
                write("pop bp");
            }
        }
        if (taken < 0 && is_cleaned_by_callee(p.convention) && p.parameter_bytes != 0) taken = p.parameter_bytes;
        if (p.has_frame || p.loads_ds || !p.saved.empty()) listed.emplace(*this, taken > 0 ? std::format("ret {}", taken) : "ret", true);
    }
    if (taken < 0 || (taken == 0 && small == "ret")) {
        put({is_far_one ? 0xCB : 0xC3});
    } else {
        put({is_far_one ? 0xCA : 0xC2});
        put_number(taken, 2);
    }
    return true;
}

void Assembler::end_procedure(const std::string& name) {
    if (!procedure_ || !is_same(procedure_->name, name)) throw Fault{1010, name};
    if (segment_ != nullptr) symbol(name).size = segment_->at - static_cast<std::uint32_t>(symbol(name).value);
    procedure_.reset();
    if (outer_procedures_.empty()) return;
    procedure_ = std::move(outer_procedures_.back());       // (what follows is the outer one's again)
    outer_procedures_.pop_back();
}

void Assembler::leave_procedures() {
    procedure_.reset();
    outer_procedures_.clear();
}

// ---- INVOKE

void Assembler::invoke(std::string_view rest) {
    std::vector<std::string> all = arguments_at_commas(rest);
    if (all.empty()) throw Fault{2008, "invoke"};
    const std::string target = all[0];
    all.erase(all.begin());

    // What it is: a procedure by its name, or a place that holds the address of one.
    const Prototype* prototype = nullptr;
    if (Symbol* const s = find(target); s != nullptr && s->prototype != nullptr && s->kind != Symbol::Kind::None) {
        if (pass_ > 1 && s->prototype_pass != pass_) throw Fault{2006, target};       // (it comes further down, and no PROTO before this says what it takes)
        prototype = &s->prototype->prototype;
    }
    Prototype unknown;
    if (prototype == nullptr) {
        Cursor c{words_of(target)};
        const Value v = operand(c);
        const Type* type = v.type;
        if (type != nullptr && type->kind == Type::Kind::Pointer) type = type->target;
        if (type != nullptr && type->kind == Type::Kind::Procedure) prototype = &type->prototype;
        else if (pass_ == 1) prototype = &unknown;
        else throw Fault{2190, target};
    }
    const Prototype p = *prototype;
    const bool wide = is_wide();
    const std::uint32_t word = wide ? 4 : 2;
    const bool takes_more = !p.parameters.empty() && p.parameters.back().type == nullptr;
    if (prototype != &unknown && (all.size() < p.parameters.size() - (takes_more ? 1 : 0) || (all.size() > p.parameters.size() && !takes_more))) throw Fault{2137, ""};

    std::uint32_t bytes = 0;
    bool uses_ax = false;
    const auto push = [&](std::size_t i) {
        const Type* const wanted = i < p.parameters.size() ? p.parameters[i].type : nullptr;
        const std::uint32_t size = wanted != nullptr ? std::max(wanted->size, 1u) : 0;
        std::string_view text = all[i];
        const std::uint32_t before = bytes;
        if (text.size() > 5 && same_name(text.substr(0, 4), "addr") && is_blank(text[4])) {
            text = trimmed(text.substr(4));
            Cursor c{words_of(text)};
            const Value v = operand(c);
            const bool is_far_address = (wanted != nullptr && wanted->kind == Type::Kind::Pointer ? is_far(wanted->distance) : size > word) && !wide;
            if (v.has_registers()) {
                if (uses_ax && wide) {
                    // (EAX holds an earlier argument: it is pushed already, and may be used again)
                }
                if (is_far_address) {
                    const bool is_stack = v.base == x86asm::R_BP || v.base == x86asm::R_EBP;
                    write(is_stack ? "push ss" : "push ds");
                    bytes += 2;
                }
                write(std::format("lea {}, {}", wide ? "eax" : "ax", text));
                write(wide ? "push eax" : "push ax");
                uses_ax = true;
                bytes += word;
                return;
            }
            if (is_far_address) {
                write(std::format("push seg {}", text));
                bytes += 2;
            }
            if (cpu_ == 0) {
                write(std::format("mov ax, offset {}", text));
                write("push ax");
                uses_ax = true;
            } else {
                write(std::format("push offset {}", text));
            }
            bytes += word;
            return;
        }
        Cursor c{words_of(text)};
        Value v = expression(c);
        if (c.is_mark("::") || c.is_mark(":")) {        // dx::ax
            const std::size_t colons = text.find("::");
            if (colons == std::string_view::npos) throw Fault{2114, std::to_string(i + 1)};
            write(std::format("push {}", trimmed(text.substr(0, colons))));
            write(std::format("push {}", trimmed(text.substr(colons + 2))));
            bytes += 2 * word;
            return;
        }
        const std::uint32_t has = v.kind == Kind::Register ? size_of_register(v.reg) : v.is_memory && v.type != nullptr ? v.type->size : 0;
        const std::uint32_t wants = size != 0 ? size : has != 0 ? std::max(has, word) : word;
        if (has == 0) {                      // a number, or an offset
            if (cpu_ == 0) {
                write(std::format("mov ax, {}", text));
                write("push ax");
                uses_ax = true;
            } else if (wants <= word) {
                write(std::format("push {}{}", wide ? "" : "", text));
            } else if (wants == 4) {
                if (cpu_ >= 3 && !wide) write(std::format("pushd {}", text));
                else {
                    write(std::format("push HIGHWORD ({})", text));
                    write(std::format("push LOWWORD ({})", text));
                }
            } else {
                throw Fault{2114, std::to_string(i + 1)};
            }
            bytes += (wants + word - 1) / word * word;
            return;
        }
        const bool is_signed = wanted != nullptr && wanted->kind == Type::Kind::Signed;
        if (has >= word) {
            if (size != 0 && has > (size + word - 1) / word * word) throw Fault{2114, std::to_string(i + 1)};
            if (has == word) {
                if (size > word && size == 4) {     // a word where two are wanted
                    if (is_signed) {
                        write(std::format("mov ax, {}", text));
                        write("cwd");
                        write("push dx");
                        write("push ax");
                    } else {
                        write("push 0");
                        write(std::format("push {}", text));
                    }
                    bytes += 4;
                    return;
                }
                write(std::format("push {}", text));
                bytes += word;
                return;
            }
            if (v.kind == Kind::Register) {
                write(std::format("push {}", text));
                bytes += has;
                return;
            }
            if (has == 4 && cpu_ >= 3 && !wide) {
                write(std::format("push dword ptr {}", text));
                bytes += 4;
                return;
            }
            for (std::uint32_t at = has; at > 0; at -= word) write(std::format("push {} ptr {}+{}", wide ? "dword" : "word", text, at - word));
            bytes += has;
            return;
        }
        // A smaller one is made wider in AX.
        const char* const ax = wide ? "eax" : "ax";
        const bool is_source_signed = v.type != nullptr && v.type->kind == Type::Kind::Signed;
        if (cpu_ >= 3) {
            write(std::format("{} {}, {}", is_source_signed ? "movsx" : "movzx", ax, text));
        } else {
            write(std::format("mov al, {}", text));
            write(is_source_signed ? "cbw" : "xor ah, ah");
        }
        write(std::format("push {}", ax));
        uses_ax = true;
        bytes = before + word;
    };
    if (is_pushed_forwards(p.convention))
        for (std::size_t i = 0; i < all.size(); ++i) push(i);
    else
        for (std::size_t i = all.size(); i-- > 0;) push(i);
    write("call " + target);
    if (!is_cleaned_by_callee(p.convention) && bytes != 0) write(std::format("add {}, {}", wide ? "esp" : "sp", bytes));
}

// ---- .IF, .WHILE, .REPEAT

namespace {

// The place of an operator at the outside of every bracket; npos when it does not stand there.
std::size_t find_outside(std::string_view text, std::string_view what) {
    int depth = 0;
    for (std::size_t i = 0; i + what.size() <= text.size(); ++i) {
        const char c = text[i];
        if (c == '"' || c == '\'') {
            i = end_of_quoted(text, i) - 1;
            continue;
        }
        if (c == '(' || c == '[') ++depth;
        else if (c == ')' || c == ']') --depth;
        else if (depth == 0 && text.substr(i, what.size()) == what) return i;
    }
    return std::string_view::npos;
}

bool is_all_in_brackets(std::string_view text) {
    if (text.size() < 2 || text.front() != '(' || text.back() != ')') return false;
    int depth = 0;
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '"' || text[i] == '\'') i = end_of_quoted(text, i) - 1;
        else if (text[i] == '(') ++depth;
        else if (text[i] == ')' && --depth == 0) return i + 1 == text.size();
    }
    return false;
}

constexpr std::pair<std::string_view, std::pair<std::string_view, std::string_view>> kFlags[] = {
    {"zero?", {"jz", "jnz"}}, {"carry?", {"jc", "jnc"}}, {"sign?", {"js", "jns"}}, {"parity?", {"jp", "jnp"}}, {"overflow?", {"jo", "jno"}}};

}  // namespace

// Jumps to `target` where the condition is `when`, and goes on where it is not.
void Assembler::jump_if(std::string_view text, bool when, const std::string& target) {
    text = trimmed(text);
    if (text.empty()) throw Fault{2154, ""};
    if (const std::size_t at = find_outside(text, "||"); at != std::string_view::npos) {
        if (when) {
            jump_if(text.substr(0, at), true, target);
            jump_if(text.substr(at + 2), true, target);
        } else {
            const std::string is_true = new_label();
            jump_if(text.substr(0, at), true, is_true);
            jump_if(text.substr(at + 2), false, target);
            write(is_true + ":");
        }
        return;
    }
    if (const std::size_t at = find_outside(text, "&&"); at != std::string_view::npos) {
        if (!when) {
            jump_if(text.substr(0, at), false, target);
            jump_if(text.substr(at + 2), false, target);
        } else {
            const std::string is_false = new_label();
            jump_if(text.substr(0, at), false, is_false);
            jump_if(text.substr(at + 2), true, target);
            write(is_false + ":");
        }
        return;
    }
    if (text.front() == '!' && !text.starts_with("!=")) return jump_if(text.substr(1), !when, target);
    if (is_all_in_brackets(text)) return jump_if(text.substr(1, text.size() - 2), when, target);
    const std::string small = in_small(text);
    for (const auto& [name, jumps] : kFlags)
        if (small == name) return write(std::format("{} {}", when ? jumps.first : jumps.second, target));

    struct Comparison {
        std::string_view mark, is, is_not, signed_is, signed_is_not;
    };
    constexpr Comparison kComparisons[] = {{"==", "je", "jne", "je", "jne"}, {"!=", "jne", "je", "jne", "je"},  {">=", "jae", "jb", "jge", "jl"},
                                           {"<=", "jbe", "ja", "jle", "jg"}, {">", "ja", "jbe", "jg", "jle"}, {"<", "jb", "jae", "jl", "jge"}};
    const auto is_signed_one = [&](std::string_view side) {
        try {
            Cursor c{words_of(side)};
            const Value v = expression(c);
            return v.type != nullptr && v.type->kind == Type::Kind::Signed;
        } catch (const Fault&) {
            return false;
        }
    };
    const auto is_number_side = [&](std::string_view side, std::int64_t* value) {
        try {
            Cursor c{words_of(side)};
            const Value v = expression(c);
            if (value != nullptr) *value = v.number;
            return v.is_number();
        } catch (const Fault&) {
            return false;
        }
    };
    for (const Comparison& one : kComparisons) {
        const std::size_t at = find_outside(text, one.mark);
        if (at == std::string_view::npos) continue;
        std::string left(trimmed(text.substr(0, at)));
        const std::string right(trimmed(text.substr(at + one.mark.size())));
        const bool is_signed = is_signed_one(left) || is_signed_one(right);
        // (a register compared with 0: OR of itself)
        std::int64_t value = 1;
        Cursor c{words_of(left)};
        const Value v = expression(c);
        if (v.kind == Kind::Register && is_number_side(right, &value) && value == 0 && (one.mark == "==" || one.mark == "!=")) write(std::format("or {0}, {0}", left));
        else write(std::format("cmp {}, {}", left, right));
        const std::string_view jump = is_signed ? (when ? one.signed_is : one.signed_is_not) : when ? one.is : one.is_not;
        return write(std::format("{} {}", jump, target));
    }
    if (const std::size_t at = find_outside(text, "&"); at != std::string_view::npos) {
        write(std::format("test {}, {}", trimmed(text.substr(0, at)), trimmed(text.substr(at + 1))));
        return write(std::format("{} {}", when ? "jne" : "je", target));
    }
    Cursor c{words_of(text)};
    const Value v = expression(c);
    if (v.is_number()) {                    // .WHILE 1
        if ((v.number != 0) == when) write("jmp " + target);
        return;
    }
    if (v.kind == Kind::Register) write(std::format("or {0}, {0}", text));
    else write(std::format("cmp {}, 0", text));
    write(std::format("{} {}", when ? "jne" : "je", target));
}

bool Assembler::block_statement(const std::string& name, std::string_view rest) {
    const auto label = [](const Block& b, std::string_view what) { return std::format("@@C{}{}", b.number, what); };
    const auto top = [&](Block::Kind kind) -> Block& {
        if (blocks_.empty() || blocks_.back().kind != kind) throw Fault{1011, name};
        return blocks_.back();
    };
    const auto once_true = [&](const std::string& target, std::string_view condition) { jump_if(condition, true, target); };
    if (name == ".if") {
        blocks_.push_back({Block::Kind::If, ++labels_});
        jump_if(rest, false, label(blocks_.back(), "n0"));
        return true;
    }
    if (name == ".elseif" || name == ".else") {
        Block& b = top(Block::Kind::If);
        if (b.had_else) throw Fault{2142, ""};
        b.has_end = true;
        const Block now = b;
        write("jmp " + label(now, "e"));
        write(label(now, std::format("n{}", now.branches)) + ":");
        ++blocks_.back().branches;
        if (name == ".else") blocks_.back().had_else = true;
        else jump_if(rest, false, label(now, std::format("n{}", now.branches + 1)));
        return true;
    }
    if (name == ".endif") {
        const Block b = top(Block::Kind::If);
        blocks_.pop_back();
        if (!b.had_else) write(label(b, std::format("n{}", b.branches)) + ":");
        if (b.has_end) write(label(b, "e") + ":");
        return true;
    }
    if (name == ".while") {
        blocks_.push_back({Block::Kind::While, ++labels_});
        blocks_.back().condition = std::string(rest);
        const Block b = blocks_.back();
        write("jmp " + label(b, "c"));
        write(label(b, "b") + ":");
        return true;
    }
    if (name == ".endw") {
        const Block b = top(Block::Kind::While);
        blocks_.pop_back();
        write(label(b, "c") + ":");
        once_true(label(b, "b"), b.condition);
        write(label(b, "e") + ":");
        return true;
    }
    if (name == ".repeat") {
        blocks_.push_back({Block::Kind::Repeat, ++labels_});
        write(label(blocks_.back(), "b") + ":");
        return true;
    }
    if (name == ".until" || name == ".untilcxz") {
        const Block b = top(Block::Kind::Repeat);
        blocks_.pop_back();
        write(label(b, "c") + ":");
        if (name == ".until") {
            jump_if(rest, false, label(b, "b"));
        } else if (rest.empty()) {
            write("loop " + label(b, "b"));
        } else {
            const std::size_t equal = find_outside(rest, "=="), other = find_outside(rest, "!=");
            const std::size_t at = std::min(equal, other);
            if (at == std::string_view::npos) throw Fault{2062, ""};
            write(std::format("cmp {}, {}", trimmed(rest.substr(0, at)), trimmed(rest.substr(at + 2))));
            write(std::format("{} {}", equal < other ? "loopne" : "loope", label(b, "b")));
        }
        write(label(b, "e") + ":");
        return true;
    }
    if (name == ".break" || name == ".continue") {
        const auto loop = std::ranges::find_if(blocks_.rbegin(), blocks_.rend(), [](const Block& b) { return b.kind != Block::Kind::If; });
        if (loop == blocks_.rend()) throw Fault{1011, name};
        const std::string target = label(*loop, name == ".break" ? "e" : "c");
        if (rest.empty()) {
            write("jmp " + target);
            return true;
        }
        std::string_view condition = rest;
        if (condition.size() > 3 && same_name(condition.substr(0, 3), ".if")) condition.remove_prefix(3);
        else throw Fault{2008, std::string(rest)};
        once_true(target, condition);
        return true;
    }
    return false;
}

}  // namespace cb::build::own_masm
