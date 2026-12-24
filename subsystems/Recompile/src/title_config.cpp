// recompile/title_config.cpp -- see title_config.hpp.
#include "recompile/title_config.hpp"

#include <algorithm>
#include <cctype>
#include <format>
#include <set>
#include <variant>
#include <vector>

#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/text.hpp"
#include "formats/xex/src/patch.h"

namespace cb::recompile::title_config {
namespace {

// ---- the TOML this form uses -------------------------------------------------------------------------------------------
// Tables ([main]) and arrays of tables ([[midasm_hook]]); a value is a string, a boolean, an integer, or an array of values or of
// inline tables ({ address = 0x..., size = 0x... }). Comments run from a # outside a string to the end of the line.

struct Value;
using Table = std::map<std::string, Value>;
struct Value {
    std::variant<std::monostate, std::string, bool, std::int64_t, std::vector<Value>, Table> v;
    std::size_t line = 0;
};

class Reader {
public:
    Reader(std::string_view text, std::string_view name) : text_(text), name_(name) {}

    // the document: "main" -> its table, "midasm_hook" -> an array of tables (each a Value holding a Table)
    struct Document {
        Table main;
        std::vector<Table> hooks;
        std::set<std::string> other;   // any other table's name
    };

    Document read() {
        Document doc;
        Table* current = nullptr;
        for (;;) {
            skip_blank();
            if (at_end()) break;
            if (peek() == '[') {
                const bool array = text_.substr(pos_).starts_with("[[");
                pos_ += array ? 2 : 1;
                skip_spaces();
                const std::string name = key();
                skip_spaces();
                expect(array ? "]]" : "]", "a table header is closed with ]");
                end_of_line();
                if (!array && name == "main") {
                    current = &doc.main;
                } else if (array && name == "midasm_hook") {
                    doc.hooks.emplace_back();
                    current = &doc.hooks.back();
                } else {
                    doc.other.insert(name);
                    current = nullptr;
                }
                continue;
            }
            const std::size_t line = line_;
            const std::string k = key();
            skip_spaces();
            expect("=", "a key is followed by =");
            skip_spaces();
            Value value = parse_value();
            value.line = line;
            end_of_line();
            if (current == nullptr) fail(std::format("`{}` is outside [main] and [[midasm_hook]]", k));
            if (current->contains(k)) fail(std::format("`{}` is given twice", k));
            current->emplace(k, std::move(value));
        }
        return doc;
    }

    [[noreturn]] void fail(const std::string& what) const { throw ParseError(name_, static_cast<std::uint32_t>(line_), 0, what); }

private:
    bool at_end() const { return pos_ >= text_.size(); }
    char peek() const { return text_[pos_]; }
    void skip_spaces() {
        while (!at_end() && (peek() == ' ' || peek() == '\t')) ++pos_;
    }
    void skip_comment() {
        if (!at_end() && peek() == '#') {
            while (!at_end() && peek() != '\n') ++pos_;
        }
    }
    void skip_blank() {
        for (;;) {
            skip_spaces();
            skip_comment();
            if (at_end()) return;
            if (peek() == '\n') {
                ++line_;
                ++pos_;
            } else if (peek() == '\r') {
                ++pos_;
            } else {
                return;
            }
        }
    }
    void end_of_line() {
        skip_spaces();
        skip_comment();
        if (!at_end() && peek() == '\r') ++pos_;
        if (!at_end() && peek() != '\n') fail("expected the end of the line");
    }
    void expect(std::string_view what, const char* why) {
        if (!text_.substr(pos_).starts_with(what)) fail(why);
        pos_ += what.size();
    }
    static bool bare(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-'; }
    std::string key() {
        if (!at_end() && peek() == '"') return string();
        const std::size_t begin = pos_;
        while (!at_end() && bare(peek())) ++pos_;
        if (pos_ == begin) fail("a key was expected");
        return std::string(text_.substr(begin, pos_ - begin));
    }
    std::string string() {
        const char quote = peek();
        ++pos_;
        std::string out;
        while (!at_end() && peek() != quote) {
            if (peek() == '\n') fail("a string is not closed on its line");
            if (quote == '"' && peek() == '\\' && pos_ + 1 < text_.size()) {
                ++pos_;
                const char e = peek();
                out += e == 'n' ? '\n' : e == 't' ? '\t' : e;
                ++pos_;
                continue;
            }
            out += peek();
            ++pos_;
        }
        if (at_end()) fail("a string is not closed");
        ++pos_;
        return out;
    }
    Value parse_value() {
        if (at_end()) fail("a value was expected");
        Value out;
        const char c = peek();
        if (c == '"' || c == '\'') {
            out.v = string();
        } else if (c == '[') {
            ++pos_;
            std::vector<Value> items;
            for (;;) {
                skip_blank();
                if (at_end()) fail("an array is not closed");
                if (peek() == ']') {
                    ++pos_;
                    break;
                }
                items.push_back(parse_value());
                skip_blank();
                if (!at_end() && peek() == ',') ++pos_;
                else if (!at_end() && peek() != ']') fail("an array item was expected, or the end of the array");
            }
            out.v = std::move(items);
        } else if (c == '{') {
            ++pos_;
            Table t;
            for (;;) {
                skip_spaces();
                if (at_end()) fail("an inline table is not closed");
                if (peek() == '}') {
                    ++pos_;
                    break;
                }
                const std::string k = key();
                skip_spaces();
                expect("=", "a key is followed by =");
                skip_spaces();
                t.emplace(k, parse_value());
                skip_spaces();
                if (!at_end() && peek() == ',') ++pos_;
                else if (!at_end() && peek() != '}') fail("an inline table's item was expected, or its end");
            }
            out.v = std::move(t);
        } else if (text_.substr(pos_).starts_with("true")) {
            pos_ += 4;
            out.v = true;
        } else if (text_.substr(pos_).starts_with("false")) {
            pos_ += 5;
            out.v = false;
        } else {
            const std::size_t begin = pos_;
            while (!at_end() && (std::isalnum(static_cast<unsigned char>(peek())) || peek() == '_' || peek() == '+' || peek() == '-')) ++pos_;
            std::string token(text_.substr(begin, pos_ - begin));
            std::erase(token, '_');
            bool negative = false;
            std::string_view t = token;
            if (t.starts_with('-') || t.starts_with('+')) {
                negative = t.front() == '-';
                t.remove_prefix(1);
            }
            int base = 10;
            if (t.starts_with("0x")) base = 16;
            else if (t.starts_with("0o")) base = 8;
            else if (t.starts_with("0b")) base = 2;
            if (base != 10) t.remove_prefix(2);
            const std::optional<std::int64_t> n = t.empty() ? std::nullopt : text::parse_int<std::int64_t>(t, base);
            if (!n) fail(std::format("`{}` is not a value this form uses", token));
            out.v = negative ? -*n : *n;
        }
        return out;
    }

    std::string_view text_;
    std::string_view name_;
    std::size_t pos_ = 0;
    std::size_t line_ = 1;
};

class Fields {
public:
    Fields(const Table& t, std::string_view name, const char* where) : t_(t), name_(name), where_(where) {}

    [[noreturn]] void fail(const Value* v, const std::string& what) const {
        throw ParseError(name_, static_cast<std::uint32_t>(v != nullptr ? v->line : 0), 0, std::format("{}: {}", where_, what));
    }
    const Value* find(const std::string& k) const {
        used_.insert(k);
        const auto it = t_.find(k);
        return it == t_.end() ? nullptr : &it->second;
    }
    std::optional<std::string> string(const std::string& k) const {
        const Value* v = find(k);
        if (v == nullptr) return std::nullopt;
        if (const auto* s = std::get_if<std::string>(&v->v)) return *s;
        fail(v, std::format("`{}` is a string", k));
    }
    bool boolean(const std::string& k) const {
        const Value* v = find(k);
        if (v == nullptr) return false;
        if (const auto* b = std::get_if<bool>(&v->v)) return *b;
        fail(v, std::format("`{}` is true or false", k));
    }
    std::uint32_t address(const std::string& k) const {
        const Value* v = find(k);
        if (v == nullptr) return 0;
        return address_of(v, k);
    }
    std::uint32_t address_of(const Value* v, const std::string& k) const {
        const auto* n = std::get_if<std::int64_t>(&v->v);
        if (n == nullptr || *n < 0 || *n > 0xFFFFFFFFll) fail(v, std::format("`{}` is a 32-bit address", k));
        return static_cast<std::uint32_t>(*n);
    }
    // every key not read
    void no_others() const {
        for (const auto& [k, v] : t_) {
            if (!used_.contains(k)) fail(&v, std::format("`{}` is not a key the one recompiler takes", k));
        }
    }

private:
    const Table& t_;
    std::string_view name_;
    const char* where_;
    mutable std::set<std::string> used_;
};

std::filesystem::path joined(const std::filesystem::path& folder, const std::string& rel) {
    const std::filesystem::path p = fs::from_text(rel);
    return (p.is_absolute() ? p : folder / p).lexically_normal();
}

}  // namespace

TitleConfig parse(std::string_view text, const std::filesystem::path& folder, std::string_view name) {
    Reader reader(text, name);
    const Reader::Document doc = reader.read();
    if (!doc.other.empty()) reader.fail(std::format("[{}] is not a table the one recompiler takes", *doc.other.begin()));
    TitleConfig c;
    const Fields main(doc.main, name, "[main]");
    const std::optional<std::string> file = main.string("file_path");
    if (!file) main.fail(nullptr, "no file_path");
    c.file = joined(folder, *file);
    if (const std::optional<std::string> p = main.string("patch_file_path"); p && !p->empty()) c.patch = joined(folder, *p);
    if (const std::optional<std::string> p = main.string("patched_file_path"); p && !p->empty()) c.patched = joined(folder, *p);
    if (const Value* v = main.find("invalid_instructions")) {
        const auto* items = std::get_if<std::vector<Value>>(&v->v);
        if (items == nullptr) main.fail(v, "`invalid_instructions` is an array of { data, size }");
        for (const Value& item : *items) {
            const auto* t = std::get_if<Table>(&item.v);
            if (t == nullptr) main.fail(v, "`invalid_instructions` is an array of { data, size }");
            const Fields f(*t, name, "an invalid instruction");
            const Value* d = f.find("data");
            const Value* s = f.find("size");
            if (d == nullptr || s == nullptr) main.fail(v, "an invalid instruction has data and a size");
            f.no_others();
            const std::uint32_t size = f.address_of(s, "size");
            if (size == 0 || size % 4 != 0) main.fail(v, "an invalid instruction's size is a nonzero multiple of 4");
            c.invalid_words[f.address_of(d, "data")] = size;
        }
    }
    const std::optional<std::string> out = main.string("out_directory_path");
    if (!out) main.fail(nullptr, "no out_directory_path");
    c.out_directory = joined(folder, *out);
    if (const std::optional<std::string> s = main.string("switch_table_file_path"); s && !s->empty()) c.switch_tables = joined(folder, *s);
    c.symbol_suffix = main.string("symbol_suffix").value_or("");
    c.suffix_function_names = main.boolean("suffix_function_names");
    c.settings.skip_lr = main.boolean("skip_lr");
    c.settings.skip_msr = main.boolean("skip_msr");
    c.settings.ctr_as_local = main.boolean("ctr_as_local");
    c.settings.xer_as_local = main.boolean("xer_as_local");
    c.settings.reserved_as_local = main.boolean("reserved_as_local");
    c.settings.cr_as_local = main.boolean("cr_as_local");
    c.settings.non_argument_as_local = main.boolean("non_argument_as_local");
    c.settings.non_volatile_as_local = main.boolean("non_volatile_as_local");
    c.relocatable = main.boolean("relocatable_code");
    for (const char* k : {"restgprlr_14_address", "savegprlr_14_address", "restfpr_14_address", "savefpr_14_address", "restvmx_14_address",
                          "savevmx_14_address", "restvmx_64_address", "savevmx_64_address", "setjmp_address", "longjmp_address"}) {
        if (const std::uint32_t a = main.address(k); a != 0) c.facts.addresses[k] = a;
    }
    if (const Value* v = main.find("functions")) {
        const auto* items = std::get_if<std::vector<Value>>(&v->v);
        if (items == nullptr) main.fail(v, "`functions` is an array of { address, size }");
        for (const Value& item : *items) {
            const auto* t = std::get_if<Table>(&item.v);
            if (t == nullptr) main.fail(v, "`functions` is an array of { address, size }");
            const Fields f(*t, name, "a function");
            const Value* a = f.find("address");
            const Value* s = f.find("size");
            if (a == nullptr || s == nullptr) main.fail(v, "a function has an address and a size");
            f.no_others();
            c.facts.functions.push_back({f.address_of(a, "address"), f.address_of(s, "size")});
        }
    }
    main.no_others();

    for (const Table& t : doc.hooks) {
        const Fields h(t, name, "[[midasm_hook]]");
        emit::MidAsmHook hook;
        const std::optional<std::string> hook_name = h.string("name");
        if (!hook_name || hook_name->empty()) h.fail(nullptr, "a hook has a name");
        hook.name = *hook_name;
        const Value* at = h.find("address");
        if (at == nullptr) h.fail(nullptr, std::format("{} has no address", hook.name));
        const std::uint32_t address = h.address_of(at, "address");
        if (const Value* regs = h.find("registers")) {
            const auto* items = std::get_if<std::vector<Value>>(&regs->v);
            if (items == nullptr) h.fail(regs, "`registers` is an array of names");
            for (const Value& r : *items) {
                const auto* s = std::get_if<std::string>(&r.v);
                const bool known = s != nullptr && !s->empty() &&
                                   (*s == "ctr" || *s == "xer" || *s == "reserved" || *s == "fpscr" ||
                                    ((s->starts_with("cr") || std::string("rfv").find((*s)[0]) != std::string::npos) &&
                                     std::all_of(s->begin() + (s->starts_with("cr") ? 2 : 1), s->end(), [](char ch) { return ch >= '0' && ch <= '9'; }) &&
                                     s->size() > (s->starts_with("cr") ? 2u : 1u)));
                if (!known) h.fail(regs, std::format("{}: a register is r<n>, f<n>, v<n>, cr<n>, ctr, xer, reserved or fpscr", hook.name));
                hook.registers.push_back(*s);
            }
        }
        hook.ret = h.boolean("return");
        hook.return_on_true = h.boolean("return_on_true");
        hook.return_on_false = h.boolean("return_on_false");
        hook.after_instruction = h.boolean("after_instruction");
        hook.jump_address = h.address("jump_address");
        hook.jump_address_on_true = h.address("jump_address_on_true");
        hook.jump_address_on_false = h.address("jump_address_on_false");
        h.no_others();
        if ((hook.ret && hook.jump_address != 0) || (hook.return_on_true && hook.jump_address_on_true != 0) ||
            (hook.return_on_false && hook.jump_address_on_false != 0)) {
            h.fail(at, std::format("{}: a hook cannot return and jump at once", hook.name));
        }
        if ((hook.ret || hook.jump_address != 0) && hook.returns_bool()) h.fail(at, std::format("{}: a hook's return or jump is direct or conditional, not both", hook.name));
        if (!c.hooks.emplace(address, std::move(hook)).second) h.fail(at, std::format("two hooks at 0x{:X}", address));
    }
    return c;
}

Bytes module_bytes(const TitleConfig& c) {
    std::error_code ec;
    if (c.patched && std::filesystem::is_regular_file(*c.patched, ec)) return fs::read_file(*c.patched);
    Bytes bytes = fs::read_file(c.file);
    if (!c.patch) return bytes;
    const Bytes patch = fs::read_file(*c.patch);
    try {
        std::vector<std::uint8_t> patched = xex::apply_patch(std::vector<std::uint8_t>(bytes.begin(), bytes.end()),
                                                             std::vector<std::uint8_t>(patch.begin(), patch.end()));
        bytes.assign(patched.begin(), patched.end());
    } catch (const std::runtime_error& e) {
        throw ToolError("xexp", 0, e.what(), std::format("the patch {} does not apply to {}", fs::to_text(*c.patch), fs::to_text(c.file)));
    }
    if (c.patched) fs::write_file(*c.patched, bytes);
    return bytes;
}

TitleConfig read(const std::filesystem::path& path) {
    const std::filesystem::path absolute = std::filesystem::absolute(path);
    return parse(fs::read_text(absolute), absolute.parent_path(), fs::to_text(absolute));
}

driver::Options options(const TitleConfig& c, std::vector<config::SwitchEntry> switches, std::string context_header) {
    driver::Options o;
    o.switches = std::move(switches);
    o.context_header = std::move(context_header);
    o.symbol_suffix = c.symbol_suffix;
    o.suffix_function_names = c.suffix_function_names;
    o.settings = c.settings;
    o.facts = c.facts;
    o.hooks = c.hooks;
    o.relocatable = c.relocatable;
    o.invalid_words = c.invalid_words;
    return o;
}

}  // namespace cb::recompile::title_config
