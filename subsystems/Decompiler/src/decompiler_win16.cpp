// decompile/decompiler_win16.cpp -- a 16-bit Windows module decompiled in rounds, and what a 16-bit function's L2 document says.
//
// Function starts come first from what the file states (entry table, relocations, agreed near-call targets). Decompiling then
// shows calls to places not yet known as functions (`func_0x...`); those are added and the module is done again, until no new
// ones appear. Then the functions whose callers pass fewer arguments than they take are stated and done again, and the helpers
// that were made part of their callers get their own text.
#include <algorithm>

#include <nlohmann/json.hpp>

#include "toolchain/watcom.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/json.hpp"
#include "core/text.hpp"
#include "decompile/decompiler.hpp"
#include "decompile/decompiler_internal.hpp"
#include "l2/backends/c.hpp"
#include "l2/l2.hpp"

namespace cb::decompile::decompiler {

namespace ir = translate::ir;
using internal::hex8;
using internal::is_word_char;
using internal::upper_hex;

namespace {

// ---- L2 documents --------------------------------------------------------------------------------------------------------------

// The nodes of a function document's body, depth first.
std::vector<ir::Node*> body_nodes(ir::Node* doc) {
    std::vector<ir::Node*> out;
    const ir::MethodDecl* method = ir::get<ir::MethodDecl>(doc);
    if (method == nullptr) return out;
    for (ir::Node* statement : ir::statements(method->body))
        for (ir::Node* n : ir::walk(statement)) out.push_back(n);
    return out;
}

const std::string& symbol_name(const ir::SymP& sym) {
    static const std::string none;
    return sym ? sym->name : none;
}

// The text after each place where `name(` stands as a call: the position of the character after the `(`.
std::vector<std::size_t> win16_call_sites(std::string_view text, std::string_view name) {
    std::vector<std::size_t> out;
    for (std::size_t at = text.find(name); at != std::string_view::npos; at = text.find(name, at + name.size())) {
        if (at != 0 && is_word_char(text[at - 1])) continue;
        std::size_t k = at + name.size();
        while (k < text.size() && text::is_space(text[k])) ++k;
        if (k < text.size() && text[k] == '(') out.push_back(k + 1);
    }
    return out;
}

// The text of a sequence of words joined by a space.
std::string win16_mods_text(ir::Node* doc) {
    const ir::MethodDecl* method = ir::get<ir::MethodDecl>(doc);
    return method == nullptr ? std::string() : text::join(method->mods, " ");
}

// The words (names and numbers) of a declaration, last first.
std::string win16_last_word(std::string_view declaration) {
    std::size_t end = declaration.size();
    while (end > 0 && !is_word_char(declaration[end - 1])) --end;
    std::size_t begin = end;
    while (begin > 0 && is_word_char(declaration[begin - 1])) --begin;
    return std::string(declaration.substr(begin, end - begin));
}

// The sizes of arguments declared so (`int2 a1`, `char *a2`): the analysis's own declarations, and a far pointer as its notes say
// -- `char *param_1` alone reads as a near one. A far pointer stated as one is `4p`: stated as a 4-byte number, 34:0146's string and
// 34:016A's copy were dereferenced as near pointers, into the data segment.
ArgumentSizes win16_argument_sizes(const std::vector<std::string>& params, const OrderedMap<std::string, std::int64_t>* pointers) {
    ArgumentSizes out;
    for (const std::string& p : params) {
        const std::string name = win16_last_word(p);
        const std::int64_t* bytes = pointers != nullptr ? pointers->find(name) : nullptr;
        const bool is_far = bytes != nullptr && *bytes == 4;
        const bool wide = internal::has_word(p, "int4") || internal::has_word(p, "uint4") || internal::has_word(p, "xunknown4") ||
                          internal::has_word(p, "float4") || internal::has_word(p, "undefined4");
        out.sizes.push_back(is_far || (p.find("__far") != std::string::npos && p.find('*') != std::string::npos) ? "4p" : wide ? "4" : "2");
    }
    return out;
}

// The bytes an argument of this type is pushed as in 16-bit code: 2 or 4; nullopt when the type does not say.
std::optional<std::int64_t> win16_pushed_bytes(const ir::TypeP& type) {
    if (!type) return std::nullopt;
    const ir::Type& t = *type;
    if (const auto* prim = std::get_if<ir::PrimType>(&t.body)) {
        switch (prim->prim) {
            case ir::Prim::I32: case ir::Prim::U32: case ir::Prim::F32: return 4;
            case ir::Prim::Bool: case ir::Prim::Char: case ir::Prim::I8: case ir::Prim::U8: case ir::Prim::I16: case ir::Prim::U16: return 2;
            default: return std::nullopt;
        }
    }
    if (const auto* pointer = std::get_if<ir::PtrType>(&t.body)) {
        if (pointer->space == ir::AddressSpace::Far || pointer->space == ir::AddressSpace::Huge || pointer->space == ir::AddressSpace::Near32) return 4;
        if (pointer->space == ir::AddressSpace::Near) return 2;
        return std::nullopt;
    }
    if (const auto* named = std::get_if<ir::ClassType>(&t.body)) {
        if (named->name == "xunknown4" || named->name == "undefined4") return 4;
        if (named->name == "xunknown1" || named->name == "xunknown2" || named->name == "undefined1" || named->name == "undefined2") return 2;
    }
    return std::nullopt;
}

// What the rounds of decompile16 ask of a function's L2 document, read from it once: a document is walked through one time, not again for every other
// function that may be called in it, and need not be held.
struct Win16Seen {
    struct Called {
        std::string name;
        std::int64_t arguments = 0;
        std::optional<std::int64_t> bytes = 0;   // what they are pushed as, where their types say
    };
    bool document = false;             // (without one its text is asked)
    std::vector<Called> calls;         // each call of a function by its name, in order
    std::vector<std::string> names;    // every name its body uses, sorted
    std::string mods;                  // the words before its name

    Win16Seen() = default;
    explicit Win16Seen(ir::Node* doc) : document(doc != nullptr) {
        if (doc == nullptr) return;
        mods = win16_mods_text(doc);
        for (ir::Node* n : body_nodes(doc)) {
            if (const ir::Name* nm = ir::get<ir::Name>(n)) names.push_back(symbol_name(nm->sym));
            const ir::Call* call = ir::get<ir::Call>(n);
            const ir::Name* target = call != nullptr ? ir::get<ir::Name>(call->target) : nullptr;
            if (target == nullptr) continue;
            Called c{symbol_name(target->sym), static_cast<std::int64_t>(call->args.size())};
            for (const ir::Node* a : call->args) {
                const std::optional<std::int64_t> pushed = win16_pushed_bytes(a->type);
                c.bytes = c.bytes && pushed ? std::optional(*c.bytes + *pushed) : std::nullopt;
            }
            calls.push_back(std::move(c));
        }
        std::ranges::sort(names);
        const auto repeated = std::ranges::unique(names);
        names.erase(repeated.begin(), repeated.end());
        names.shrink_to_fit();
    }

    std::set<Va> placeholders(std::string_view text) const {
        std::set<Va> out;
        if (!document) {   // (the calls of its text, `func_0x<8 hex> (`)
            for (const internal::Placeholder& p : internal::find_placeholders(text)) {
                std::size_t k = p.at + 7 + 8;
                while (k < text.size() && text::is_space(text[k])) ++k;
                if (k < text.size() && text[k] == '(') out.insert(*text::parse_int<Va>(p.digits, 16));
            }
            return out;
        }
        for (const Called& c : calls) {
            const std::vector<internal::Placeholder> found = internal::find_placeholders(c.name);
            if (found.size() == 1 && found[0].at == 0 && c.name.size() == 15) out.insert(*text::parse_int<Va>(found[0].digits, 16));
        }
        return out;
    }
    bool calls_it(std::string_view text, std::string_view name) const {
        if (!document) return !win16_call_sites(text, name).empty();
        return std::ranges::any_of(calls, [&](const Called& c) { return c.name == name; });
    }
    bool mentions(std::string_view text, std::string_view name) const {
        if (!document) return text.find(name) != std::string_view::npos;
        return std::ranges::binary_search(names, name, std::less<>());
    }
    bool passes_fewer(std::string_view text, std::string_view name, const ArgumentSizes& own) const {
        const std::int64_t count = static_cast<std::int64_t>(own.sizes.size());
        if (!document) return std::ranges::any_of(call_arguments(text, name, nullptr), [&](std::int64_t n) { return n < count; });
        std::int64_t taken = 0;
        for (const std::string& size : own.sizes) taken += *text::parse_int<std::int64_t>(text::trim(size, "p"), 10);
        return std::ranges::any_of(calls, [&](const Called& c) { return c.name == name && (c.bytes ? *c.bytes < taken : c.arguments < count); });
    }
};

}  // namespace

std::set<Va> placeholders(std::string_view text, ir::Node* doc) { return Win16Seen(doc).placeholders(text); }

bool calls(std::string_view text, ir::Node* doc, std::string_view name) { return Win16Seen(doc).calls_it(text, name); }

bool mentions(std::string_view text, ir::Node* doc, std::string_view name) { return Win16Seen(doc).mentions(text, name); }

std::vector<std::int64_t> call_arguments(std::string_view text, std::string_view name, ir::Node* doc) {
    std::vector<std::int64_t> out;
    if (doc != nullptr) {
        for (const Win16Seen::Called& c : Win16Seen(doc).calls)
            if (c.name == name) out.push_back(c.arguments);
        return out;
    }
    for (const std::size_t open : win16_call_sites(text, name)) {
        std::int64_t depth = 1, n = 0;
        bool seen = false;
        for (std::size_t k = open; k < text.size() && depth != 0; ++k) {
            const char ch = text[k];
            if (ch == '(' || ch == '[') ++depth;
            else if (ch == ')' || ch == ']') --depth;
            else if (ch == ',' && depth == 1) ++n;
            if (depth != 0 && !text::is_space(ch)) seen = true;
        }
        out.push_back(seen ? n + 1 : 0);
    }
    return out;
}

bool passes_fewer(std::string_view text, std::string_view name, ir::Node* doc, const ArgumentSizes& own) { return Win16Seen(doc).passes_fewer(text, name, own); }

std::optional<ArgumentSizes> own_arguments(const translate::native_l2::Library& library, std::string_view text, std::string_view name,
                                           ir::Node* doc, const OrderedMap<std::string, std::int64_t>* pointers) {
    if (doc != nullptr) {
        std::vector<std::string> params;
        if (const ir::MethodDecl* method = ir::get<ir::MethodDecl>(doc)) {
            for (ir::Node* p : method->params) {
                const ir::Param* param = ir::get<ir::Param>(p);
                if (param == nullptr) throw InternalError("a parameter of a function document is not a Param");
                params.push_back(library.type_text(param->type ? translate::l2::type_to_json(param->type) : Json(nullptr), translate::backends::c::param_name(*param)));
            }
        }
        return win16_argument_sizes(params, pointers);
    }
    const std::string_view head = text.substr(0, text.find('{'));
    for (std::size_t at = head.find(name); at != std::string_view::npos; at = head.find(name, at + 1)) {
        if (at != 0 && is_word_char(head[at - 1])) continue;
        const std::size_t open = at + name.size();
        if (open >= head.size() || head[open] != '(') continue;
        const std::size_t close = head.find(')', open + 1);
        if (close == std::string_view::npos) continue;
        std::vector<std::string> params;
        for (const std::string_view p : text::split(head.substr(open + 1, close - open - 1), ',')) {
            const std::string_view trimmed = text::trim(p);
            if (!trimmed.empty() && trimmed != "void") params.emplace_back(trimmed);
        }
        return win16_argument_sizes(params, pointers);
    }
    return std::nullopt;
}

std::string by_their_names(std::string_view text, const std::map<std::string, std::string>& known) {
    std::string out;
    std::size_t from = 0;
    for (const internal::Placeholder& p : internal::find_placeholders(text)) {
        const auto name = known.find(p.digits);
        if (name == known.end()) continue;
        out.append(text.substr(from, p.at - from));
        out += name->second;
        from = p.at + 7 + 8;
    }
    out.append(text.substr(from));
    return out;
}

// ---- decompile16 ------------------------------------------------------------------------------------------------------------

namespace {

using Own = std::optional<ArgumentSizes>;

struct Win16Lost {
    Va va = 0;
    ArgumentSizes sizes;
};

// What was read of a function (its document, and the arguments it declares).
struct Win16Read {
    Win16Seen seen;
    Own own;
};
using Win16Reads = std::map<std::string, Win16Read>;

const Win16Read& win16_read_of(const Win16Reads& reads, const std::string& name) {
    static const Win16Read none;
    const auto it = reads.find(name);
    return it == reads.end() ? none : it->second;
}

const std::string& win16_text_of(const OrderedMap<std::string, std::string>& out, const std::string& name) {
    static const std::string none;
    const std::string* t = out.find(name);
    return t != nullptr ? *t : none;
}

// A cdecl function's own arguments' sizes, when they come to the bytes its instructions read through BP (describe.args_read);
// otherwise none -- its own text is wrong too (SETUPX's 25:0F96 once declared one word and read a far pointer). Its convention
// from its L2 document (the words before its name), or without one from its text.
Own win16_own_if_read(const OrderedMap<std::string, std::string>& out, Va va, const std::string& name, const describe::NeDescription& d, const Win16Reads& reads) {
    const std::string& text = win16_text_of(out, name);
    const Win16Read& read_of = win16_read_of(reads, name);
    const std::string head = read_of.seen.document ? read_of.seen.mods : text.substr(0, text.find('{'));
    if (head.find("__cdecl16") == std::string::npos) return std::nullopt;
    const Own& own = read_of.own;
    if (!own || own->sizes.empty()) return std::nullopt;
    const describe::SegOff place = core16::where(va);
    const auto bytes = d.segment_bytes.find(place.seg);
    std::optional<std::int64_t> later;
    for (const auto& kv : d.names) {
        const describe::SegOff other = core16::where(kv.first);
        if (other.seg == place.seg && other.off > place.off) later = later ? std::min<std::int64_t>(*later, other.off) : other.off;
    }
    const std::int64_t length = bytes != d.segment_bytes.end() ? static_cast<std::int64_t>(bytes->second.size()) : 0;
    const describe::Distance kind = head.find("16far") != std::string::npos ? describe::Distance::Far : describe::Distance::Near;
    const std::optional<std::int64_t> read = bytes != d.segment_bytes.end()
                                                 ? describe::args_read(d.loaded(place.seg), place.off, later ? *later : length, kind)
                                                 : describe::args_read(describe::Code16(Bytes()), place.off, later ? *later : length, kind);
    std::int64_t sum = 0;
    for (const std::string& s : own->sizes) sum += *text::parse_int<std::int64_t>(text::trim(s, "p"), 10);
    if (!read || *read != sum) return std::nullopt;
    return own;
}

// The functions some call passes fewer arguments to than they themselves take (cdecl ones, whose own arguments are what they
// read: stated from a wrong text, the function was made worse).
std::vector<Win16Lost> win16_arguments_lost(const OrderedMap<std::string, std::string>& out, const std::map<Va, std::string>& by_va,
                                            const describe::NeDescription& d, const Win16Reads& reads) {
    std::vector<Win16Lost> lost;
    for (const auto& [va, name] : by_va) {
        const Own own = win16_own_if_read(out, va, name, d, reads);
        if (!own) continue;
        for (const auto& [other, t] : out) {
            const Win16Seen& seen = win16_read_of(reads, other).seen;
            if (other == name || !seen.mentions(t, name)) continue;
            if (seen.passes_fewer(t, name, *own)) {
                lost.push_back({va, *own});
                break;
            }
        }
    }
    return lost;
}

// The description's lines for these functions given their arguments' sizes (its 7th field, `4,2,2`: a far pointer one argument of
// four bytes, not two words -- as words, 34:0146's pointer was put back together as a near one, and SUWIN faulted in it).
void win16_state_arguments(describe::NeDescription& d, const std::vector<Win16Lost>& lost) {
    for (std::string& line : d.lines) {
        std::vector<std::string> parts;
        for (const std::string_view p : text::split(line, '\t')) parts.emplace_back(p);
        if (parts[0] != "F" || parts.size() < 5) continue;
        const std::optional<std::int64_t> va = text::parse_int<std::int64_t>(parts[1], 16);
        for (const Win16Lost& l : lost) {
            if (!va || l.va != *va) continue;
            while (parts.size() < 6) parts.push_back("0");
            parts.resize(6);
            parts.push_back(text::join(l.sizes.sizes, ","));
            line = text::join(parts, "\t");
            break;
        }
    }
    d.write();
}

// The description's lines of the functions that take arguments in registers (_fastcall) given where each argument is: the registers their instructions
// read, then the sizes of their stack arguments as the analysis found them -- in words where those are not all their return takes off. The model alone has
// AX, DX and BX filled in that order: a near pointer in BX came with an unset DX and AX before it at each call (NETDI's 27:0452). The addresses stated.
std::set<Va> win16_state_registers(describe::NeDescription& d, const std::map<Va, std::string>& by_va, const Win16Reads& reads) {
    std::set<Va> stated;
    for (std::string& line : d.lines) {
        std::vector<std::string> parts;
        for (const std::string_view p : text::split(line, '\t')) parts.emplace_back(p);
        if (parts[0] != "F" || parts.size() < 5 || !parts[4].starts_with("__fastcall16")) continue;
        const std::optional<Va> va = text::parse_int<Va>(parts[1], 16);
        const std::optional<std::int64_t> pop = text::parse_int<std::int64_t>(parts[3]);
        const auto name = va ? by_va.find(*va) : by_va.end();
        if (!pop || *pop < 0 || name == by_va.end()) continue;
        const describe::SegOff place = core16::where(*va);
        if (!d.segment_bytes.contains(place.seg)) continue;
        const describe::RegisterArguments taken = describe::register_argument_bits(d.loaded(place.seg), place.off);
        std::vector<std::string> sizes;
        if (taken.ax != 0) sizes.push_back("ax");
        if (taken.dx != 0) sizes.push_back("dx");
        if (taken.bx != 0) sizes.push_back("bx");
        if (sizes.empty()) continue;
        std::vector<std::string> stack;
        std::int64_t sum = 0;
        if (const Own& own = win16_read_of(reads, name->second).own) {
            std::size_t k = 0;   // (past those the model put in registers)
            while (k < own->sizes.size() && k < 3 && own->sizes[k] == "2") ++k;
            for (; k < own->sizes.size(); ++k) {
                stack.push_back(own->sizes[k]);
                sum += *text::parse_int<std::int64_t>(text::trim(own->sizes[k], "p"), 10);
            }
        }
        if (sum != *pop) stack.assign(static_cast<std::size_t>(*pop / 2), "2");
        sizes.insert(sizes.end(), stack.begin(), stack.end());
        while (parts.size() < 6) parts.push_back("0");
        parts.resize(6);
        parts.push_back(text::join(sizes, ","));
        line = text::join(parts, "\t");
        stated.insert(*va);
    }
    if (!stated.empty()) d.write();
    return stated;
}

std::map<std::string, std::string> win16_known_names(const std::map<Va, std::string>& names) {
    std::map<std::string, std::string> known;
    for (const auto& [va, name] : names) known[hex8(va)] = name;
    return known;
}

}  // namespace

// Decompile a 16-bit Windows module. Function starts come first from what the file states (entry table, relocations, agreed
// near-call targets). Decompiling then shows calls to places not yet known as functions (`func_0x...`); those are added and the
// module is done again, until no new ones appear.
c_text::Decompiled16 Decompiler::decompile16(const std::filesystem::path& module, const std::optional<std::filesystem::path>& outdir_given) {
    return decompile16(module, outdir_given, 4);
}

c_text::Decompiled16 Decompiler::decompile16(const std::filesystem::path& module, const std::optional<std::filesystem::path>& outdir_given, int rounds,
                                              bool keep_trees) {
    const std::string stem = text::lower(fs::to_text(module.filename()));
    const std::filesystem::path folder = outdir_given ? *outdir_given : scratch_for({"decompiler16", stem});
    auto d = std::make_shared<describe::NeDescription>(describe::describe16(formats::ne::Module::open_file(module), folder,
                                                                           context_.environment->knowledge(), describe::Policy::from_environment()));
    const translate::native_l2::Library& lib = library();
    // (what the rounds ask of each function is read as it comes: its document, unless the caller wants it, is let go then)
    const auto run_read = [&](const std::filesystem::path& description, std::span<const Va> only, Win16Reads& reads) {
        return run(description, only, RunOptions{.l2 = true, .write = false,
                                                 .each = [&](const std::string& name, const std::string& text, const FunctionNotes& n) {
                                                     reads.insert_or_assign(name, Win16Read{Win16Seen(n.l2), own_arguments(lib, text, name, n.l2, &n.pointers)});
                                                 },
                                                 .keep_trees = keep_trees});
    };
    Win16Reads reads;
    Run got = run_read(d->path, {}, reads);
    OrderedMap<std::string, std::string> out = std::move(got.texts);
    std::map<Va, std::string> by_va = std::move(got.by_va);
    std::map<std::string, FunctionNotes> notes = std::move(got.notes);   // {name: its facts}
    auto update = [&](Run more) {
        for (auto& [name, text] : more.texts) out.insert_or_assign(name, std::move(text));
        for (auto& [name, n] : more.notes) notes[name] = std::move(n);
        for (const auto& [va, name] : more.by_va) by_va[va] = name;
    };
    for (int round = 0; round < rounds; ++round) {
        std::set<Va> news;
        for (const auto& [name, text] : out)
            for (const Va va : win16_read_of(reads, name).seen.placeholders(text)) news.insert(va);
        for (auto it = news.begin(); it != news.end();) {
            if (d->names.contains(*it) || !d->inside(*it)) it = news.erase(it);
            else ++it;
        }
        if (news.empty()) break;
        for (const Va va : news) {
            const describe::SegOff place = core16::where(va);
            const std::string name = "sub_" + std::to_string(place.seg) + "_" + upper_hex(place.off, 4);
            d->names[va] = name;
            d->where_map[va] = place;
            d->lines.push_back(describe::model_line(*d, va, name));
        }
        d->write();
        // the new ones -- and again every function that calls one: it was made while the callee was unknown, a default near
        // function (a far call's pushed CS read as its first argument, the last one lost); now its prototype is known
        std::set<Va> both = news;
        for (const auto& [va, name] : by_va)
            for (const Va c : news)
                if (win16_read_of(reads, name).seen.mentions(win16_text_of(out, name), "func_0x" + hex8(c))) {
                    both.insert(va);
                    break;
                }
        update(run_read(d->path, std::vector<Va>(both.begin(), both.end()), reads));
    }
    // One that takes arguments in registers: which, and what its stack ones are, stated; it and its callers done again.
    if (const std::set<Va> stated = win16_state_registers(*d, by_va, reads); !stated.empty()) {
        std::set<Va> both = stated;
        for (const auto& [va, name] : by_va)
            for (const Va c : stated)
                if (c != va && win16_read_of(reads, name).seen.calls_it(win16_text_of(out, name), by_va.at(c))) {
                    both.insert(va);
                    break;
                }
        update(run_read(d->path, std::vector<Va>(both.begin(), both.end()), reads));
    }
    // A function its callers clean up after (cdecl) has its arguments left to the analysis, which decides at each call on its own:
    // SETUPX's allocator 24:0F1E takes a size, and 11 of its 25 callers were made to pass none (sub_3_7E58's block got whatever
    // the stack held: Setup's SU99405). Where a call passes fewer than the function itself takes, the function's own argument
    // words are stated, and it and its callers are done again. (Stated for every such function, all 578 of SETUPX's texts
    // changed, their pointers made words, and new faults.)
    const std::vector<Win16Lost> lost = win16_arguments_lost(out, by_va, *d, reads);
    if (!lost.empty()) {
        win16_state_arguments(*d, lost);
        std::set<std::string> lost_names;
        for (const Win16Lost& l : lost) lost_names.insert(by_va.at(l.va));
        std::set<Va> callers;
        for (const auto& [va, name] : by_va)
            for (const std::string& c : lost_names)
                if (c != name && win16_read_of(reads, name).seen.calls_it(win16_text_of(out, name), c)) {
                    callers.insert(va);
                    break;
                }
        std::set<Va> both = callers;
        for (const Win16Lost& l : lost) both.insert(l.va);
        Win16Reads again;
        Run more = run_read(d->path, std::vector<Va>(both.begin(), both.end()), again);
        // (and of what is done again, only the callers that passed too few are taken: the rest -- the stated functions themselves,
        // callers that passed all -- kept as they were. Taken whole, the analysis's second look made other mistakes: 25:0F96 lost
        // one of its own two arguments, 30:00F6 wrote through a pointer it had read right before)
        std::set<std::string> short_callers;
        for (const Va va : callers) {
            const std::string& n = by_va.at(va);
            bool any = false;
            for (const Win16Lost& l : lost) {
                const std::string& callee = by_va.at(l.va);
                if (callee == n) continue;
                any = any || win16_read_of(reads, n).seen.passes_fewer(win16_text_of(out, n), callee, l.sizes);
            }
            if (any) short_callers.insert(n);
        }
        // (and one whose own arguments the second look changed is not taken either: 25:0F96, two words become one, faulted -- its
        // calls passed in full, its own frame read wrong)
        std::vector<std::string> taken;
        for (const auto& [n, t] : more.texts) {
            if (!short_callers.contains(n)) continue;
            if (win16_read_of(again, n).own == win16_read_of(reads, n).own) taken.push_back(n);
        }
        for (const std::string& n : taken) {
            out.insert_or_assign(n, std::move(more.texts.at(n)));
            notes[n] = std::move(more.notes.at(n));
            reads.insert_or_assign(n, std::move(again.at(n)));
        }
    }
    // a helper made part of its callers (describe.register_helper: `inline`) is still a function of the module, at its place, for
    // whatever else it reaches: its own text, from the description with it as an ordinary function
    if (!d->inlined.empty()) {
        describe::Description own;
        own.path = d->path.parent_path() / "description_own.txt";
        for (const std::string& line : d->lines) {
            std::vector<std::string> p;
            for (const std::string_view f : text::split(line, '\t')) p.emplace_back(f);
            std::string made = line;
            if (p[0] == "F" && p.size() > 4 && text::trim(p[4]) == "inline") {
                const Va va = *text::parse_int<Va>(p[1], 16);
                if (d->inlined.contains(va)) made = describe::model_line(*d, va, p[2]);
            }
            own.lines.push_back(std::move(made));
        }
        own.write();
        update(run_read(own.path, std::vector<Va>(d->inlined.begin(), d->inlined.end()), reads));
    }
    // A function found only because another called it was decompiled after its callers, whose text still calls it `func_0x<address>`
    // -- a name nothing has. The callers are given its name.
    const std::map<std::string, std::string> known = win16_known_names(d->names);
    if (!known.empty()) {
        OrderedMap<std::string, std::string> renamed;
        for (const auto& [name, text] : out) renamed.insert_or_assign(name, by_their_names(text, known));
        out = std::move(renamed);
    }
    for (auto& [name, facts] : notes) {   // (its L2 document's calls by those names too)
        if (facts.l2 == nullptr || known.empty()) continue;
        const std::string dumped = json::dump(translate::l2::to_json(*facts.l2), json::Style::Compact);
        const std::string changed = by_their_names(dumped, known);
        if (changed == dumped) continue;
        std::lock_guard<std::mutex> hold(arena_lock_);
        facts.l2 = translate::l2::from_json(*arena_, json::parse(changed));
    }
    d->notes.clear();
    for (const auto& [name, text] : out)
        if (const auto n = notes.find(name); n != notes.end()) d->notes[name] = n->second;
    c_text::Decompiled16 result;
    result.texts = std::move(out);
    for (const auto& [va, name] : by_va) result.order.push_back(name);
    result.by_va = std::move(by_va);
    result.description = d;
    result.arena = trees_home();
    return result;
}

}  // namespace cb::decompile::decompiler
