// The lines of a source as they are worked on: files, macros, loops, conditions, and texts put in place of their names.
#include <algorithm>
#include <format>
#include <utility>

#include "build/masm/assembler.hpp"

namespace cb::build::own_masm {

namespace {

constexpr int kDeepest = 40;                // macros in macros, texts in texts

constexpr std::string_view kLoops[] = {"rept", "repeat", "for", "irp", "forc", "irpc", "while"};
constexpr std::string_view kTexts[] = {"equ", "textequ", "catstr", "substr", "instr", "sizestr", "="};

// The first word of a line, taken off it with the blanks behind it.
std::string_view take_word(std::string_view& line) {
    line = trimmed(line);
    std::size_t end = 0;
    if (!line.empty() && (starts_name(line[0]) || line[0] == '.' || line[0] == '%')) {
        for (end = 1; end < line.size() && is_in_name(line[end]);) ++end;
    } else if (!line.empty()) {
        end = 1;
    }
    const std::string_view word = line.substr(0, end);
    line = trimmed(line.substr(end));
    return word;
}

// `a, b<c,d>, e`: at the commas that stand in no brackets and no quotes.
std::vector<std::string_view> at_commas(std::string_view list) {
    std::vector<std::string_view> out;
    std::size_t from = 0;
    int depth = 0;
    for (std::size_t i = 0; i < list.size(); ++i) {
        const char c = list[i];
        if (c == '!' && depth > 0) ++i;
        else if (c == '"' || c == '\'') i = end_of_quoted(list, i) - 1;
        else if (c == '<' || c == '(') ++depth;
        else if ((c == '>' || c == ')') && depth > 0) --depth;
        else if (c == ',' && depth == 0) {
            out.push_back(trimmed(list.substr(from, i - from)));
            from = i + 1;
        }
    }
    out.push_back(trimmed(list.substr(from)));
    return out;
}

std::vector<std::string> lines_of(const std::string& text) {
    std::vector<std::string> out;
    for (std::size_t at = 0; at < text.size();) {
        const std::size_t end = std::min(text.find('\n', at), text.size());
        std::string line = text.substr(at, end - at);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (const std::size_t eof = line.find('\x1A'); eof != std::string::npos) {
            line.resize(eof);
            out.push_back(std::move(line));
            break;
        }
        out.push_back(std::move(line));
        at = end + 1;
    }
    return out;
}

}  // namespace

void Assembler::play(Source& source) {
    int depth = 0;
    for (const Source* s = source_; s != nullptr; s = s->caller) ++depth;
    if (depth > kDeepest) throw Fault{2123, ""};
    source.caller = std::exchange(source_, &source);
    const std::size_t conditions = conditions_.size();
    while (source.next < source.lines->size() && !source.is_left && !has_ended_) {
        source.line = static_cast<std::uint32_t>(source.next + 1);
        std::string line = (*source.lines)[source.next++];
        const Listed listed(*this, line);
        // (a line that ends with \ goes on)
        for (std::string_view shown = trimmed(without_comment(line)); shown.ends_with('\\') && source.next < source.lines->size(); shown = trimmed(without_comment(line))) {
            if (listing_) listing_->go_on((*source.lines)[source.next]);
            line = std::string(shown.substr(0, shown.size() - 1)) + " " + (*source.lines)[source.next++];
        }
        try {
            statement(line);
        } catch (const Fault& f) {
            report(f);
        }
    }
    if (conditions_.size() > conditions) {
        if (!source.is_left && !has_ended_) report({1007, ""});
        conditions_.resize(conditions);
    }
    source_ = source.caller;
}

void Assembler::play_lines(const std::vector<std::string>& lines) {
    Source inner;
    inner.lines = &lines;
    play(inner);
    // (EXITM in a loop leaves the loop only; its value belongs to the macro around it)
}

void Assembler::statement(std::string_view line) {
    if (comment_until_ != 0) {
        if (line.find(comment_until_) != std::string_view::npos) comment_until_ = 0;
        return;
    }
    line = trimmed(without_comment(line));
    if (line.empty()) return;
    std::string_view rest = line;
    const std::string first = in_small(take_word(rest));
    if (is_active() && first == "comment" && !rest.empty()) {
        if (rest.substr(1).find(rest[0]) == std::string_view::npos) comment_until_ = rest[0];
        return;
    }
    if (condition_statement(line)) return;
    if (!is_active()) {
        if (listing_) listing_->skipped();
        return;
    }
    active_statement(std::string(line), 0);
}

// ---- Conditions

bool Assembler::condition_statement(std::string_view line) {
    std::string_view rest = line;
    std::string word = in_small(take_word(rest));
    if (word == "%") word = in_small(take_word(rest));
    if (word == "else" || word == "endif") {
        if (conditions_.empty()) throw Fault{1008, word};
        Condition& c = conditions_.back();
        if (listing_ && !c.is_outer_active) listing_->skipped();
        if (word == "endif") {
            conditions_.pop_back();
            return true;
        }
        if (c.had_else) throw Fault{2008, word};
        c.had_else = true;
        c.is_active = c.is_outer_active && !c.was_true;
        return true;
    }
    const bool is_else = word.starts_with("elseif");
    std::string kind = is_else ? word.substr(4) : word;
    static constexpr std::string_view kKinds[] = {"if", "ife", "ifdef", "ifndef", "ifb", "ifnb", "ifidn", "ifidni", "ifdif", "ifdifi", "if1", "if2"};
    if (!is_among(kKinds, std::string_view(kind))) return false;
    if (is_else && conditions_.empty()) throw Fault{1008, word};
    const bool outer = is_else ? conditions_.back().is_outer_active : is_active();
    const bool is_asked = outer && !(is_else && (conditions_.back().was_true || conditions_.back().had_else));
    if (listing_ && !outer) listing_->skipped();
    // (it stands even when what it asks is wrong: its ENDIF comes)
    if (is_else) conditions_.back().is_active = false;
    else conditions_.push_back({false, false, outer});
    if (!is_asked) return true;

    bool is_true = false;
    if (kind == "if" || kind == "ife") {
        is_true = (number_in(expanded(rest)) != 0) == (kind == "if");
    } else if (kind == "if1" || kind == "if2") {
        is_true = kind == "if1";
    } else if (kind == "ifdef" || kind == "ifndef") {
        const std::string_view name = take_word(rest);
        const std::string small = in_small(name);
        const bool is_defined = find_defined(name) != nullptr || basic_types_.contains(small) || known_text(name).has_value();
        is_true = is_defined == (kind == "ifdef");
    } else {
        const std::vector<std::string> items = text_items(rest);
        const std::string a = items.empty() ? "" : items[0];
        if (kind == "ifb" || kind == "ifnb") {
            is_true = trimmed(a).empty() == (kind == "ifb");
        } else {
            if (items.size() < 2) throw Fault{2051, ""};
            const bool is_same = kind.ends_with('i') ? same_name(a, items[1]) : a == items[1];
            is_true = is_same == kind.starts_with("ifidn");
        }
    }
    conditions_.back().is_active = is_true;
    conditions_.back().was_true |= is_true;
    return true;
}

// ---- A statement that counts

void Assembler::active_statement(std::string line, int depth) {
    if (depth > kDeepest) throw Fault{2123, ""};
    std::string_view shown = trimmed(line);
    if (shown.empty()) return;
    if (shown.front() == '%') {             // everything in it is put in, in quotes too
        std::string_view rest = shown.substr(1);
        std::string_view after = rest;
        if (in_small(take_word(after)) == "out") {
            return;
        }
        return active_statement(expanded(rest, true), depth + 1);
    }
    std::string_view rest = shown;
    const std::string_view first_as_written = take_word(rest);
    const std::string first = in_small(first_as_written);
    std::string_view behind = rest;
    std::string second = in_small(take_word(behind));
    if (second == "&") second = in_small(take_word(behind));       // X &MACRO, out of a loop's body

    if (first == ":") {                     // a place that GOTO goes to
        return;
    }
    if (second == "macro") return define_macro(std::string(first_as_written), behind);
    if (is_among(kTexts, std::string_view(second)) && !first.empty() && (starts_name(first[0]) || first[0] == '.')) {
        if (text_statement(shown)) return;
    }
    if (is_among(kLoops, std::string_view(first))) {
        loop_statement(shown);
        return;
    }
    if (first == "endm") throw Fault{1008, "endm"};
    if (first == "exitm") {
        Source* s = source_;
        if (s == nullptr) return;
        if (!rest.empty()) {
            const std::string value = text_item(rest);
            for (Source* m = s; m != nullptr; m = m->caller) {
                m->is_left = true;
                if (!m->is_macro) continue;
                m->result = value;
                m->has_result = true;
                break;
            }
            return;
        }
        s->is_left = true;
        return;
    }
    if (first == "goto") {
        Source* s = source_;
        while (s != nullptr && !s->is_macro) {
            s->is_left = true;
            s = s->caller;
        }
        if (s == nullptr) throw Fault{2008, "goto"};
        for (std::size_t i = 0; i < s->lines->size(); ++i) {
            const std::string_view l = trimmed((*s->lines)[i]);
            if (l.starts_with(':') && same_name(trimmed(without_comment(l.substr(1))), trimmed(rest))) {
                s->next = i + 1;
                s->is_left = false;
                return;
            }
        }
        throw Fault{2006, std::string(rest)};
    }
    if (first == "purge") {
        for (const std::string_view name : at_commas(rest))
            if (Symbol* const s = find_defined(name); s != nullptr && s->kind == Symbol::Kind::Macro) s->kind = Symbol::Kind::None;
        return;
    }
    if (first == "include") return include_file(rest);
    if (first == "echo") {
        const std::string text(rest);
        if (pass_ == 1) output_ += text + "\n";
        return;
    }

    // name:  statement
    if (second == ":" && !first.empty() && (starts_name(first[0]) || first[0] == '@')) {
        const bool is_outside = behind.starts_with(':');
        const std::string_view after = trimmed(is_outside ? behind.substr(1) : behind);
        std::string name(first_as_written);
        // (es: movsb)
        const bool is_prefix = first == "es" || first == "cs" || first == "ss" || first == "ds" || first == "fs" || first == "gs";
        if (!is_prefix) {
            if (const auto text = known_text(name)) name = *text;
            if (name == "@@") name = "@@" + std::to_string(++unnamed_);
            static const Type kPlace{.kind = Type::Kind::Code, .name = "near"};
            if (!open_types_.empty()) throw Fault{2008, name};
            if (procedure_ && !procedure_->is_begun) begin_procedure();
            define_label(name, &kPlace, 1, procedure_.has_value() && is_scoped_ && !is_outside);
            list_place();
            if (!after.empty()) active_statement(std::string(after), depth);
            return;
        }
    }

    // a macro
    if (Symbol* const s = find_defined(first_as_written); s != nullptr && s->kind == Symbol::Kind::Macro) {
        if (!(s->macro->is_function && rest.starts_with('('))) {
            // (the name may stand before a statement of its own: a data item's label is not one)
            call_macro(*s, rest);
            return;
        }
    }
    const std::string full = expanded(shown);
    if (full != shown) {
        // What stands in place of a name may be anything: it is looked at again, unless nothing but operands changed.
        return active_statement(full, depth + 1);
    }

    Cursor c{words_of(shown)};
    if (!open_types_.empty()) {
        if (in_structure(std::string(shown), c)) return;
        c.at = 0;
    }
    if (directive(std::string(shown), c)) return;
    c.at = 0;
    if (named_directive(std::string(shown), c)) return;
    c.at = 0;
    if (instruction(std::string(shown), c)) return;
    throw Fault{2008, std::string(first_as_written)};
}

// ---- Texts

bool Assembler::text_statement(std::string_view line) {
    std::string_view rest = line;
    const std::string name(take_word(rest));
    const std::string how = in_small(take_word(rest));
    if (how == "=") {
        Cursor c{words_of(expanded(rest))};
        const Value v = expression(c);
        if (!c.is_end()) throw Fault{2008, c.peek().text};
        if (listing_ && std::ranges::any_of(c.words, [](const Word& w) { return w.text == "$"; })) list_place();
        if (v.is_unknown && !v.is_number()) return true;        // (a place that comes later: known in the next pass)
        define_value(name, v, true);
        list_value(name, false);
        return true;
    }
    if (how == "textequ" || how == "catstr") {
        std::string all;
        if (!rest.empty())
            for (const std::string& one : text_items(rest)) all += one;
        define_text(name, all);
        list_value(name, false);
        return true;
    }
    if (how == "equ") {
        if (rest.starts_with('<') && end_of_literal(rest, 0) == rest.size()) {
            define_text(name, text_of_literal(rest.substr(1, rest.size() - 2)));
            list_value(name, true);
            return true;
        }
        // A number when it is one, a place without registers when it is that, and else a text.
        const std::string shown = expanded(rest);
        const Symbol* const before = find(name);
        const bool was_text = before != nullptr && before->kind == Symbol::Kind::Text;
        try {
            Cursor c{words_of(shown)};
            const Value v = expression(c);
            if (c.is_end() && !v.is_unknown && !was_text) {
                if (v.is_number() || (v.kind == Value::Kind::Address && v.segment != nullptr && v.part == Value::Part::Place && !v.has_registers() && v.frame_register == 0 && !v.is_segment_itself &&
                    v.external == nullptr)) {
                    define_value(name, v, false);
                    if (listing_ && std::ranges::any_of(c.words, [](const Word& w) { return w.text == "$"; })) list_place();
                    list_value(name, true);
                    return true;
                }
            }
        } catch (const Fault&) {
        }
        define_text(name, std::string(rest));
        list_value(name, true);
        return true;
    }
    const std::vector<std::string_view> parts = at_commas(rest);
    if (how == "sizestr") {
        define_number(name, static_cast<std::int64_t>(text_item(rest).size()), true);
        list_value(name, false);
        return true;
    }
    if (how == "instr") {
        std::size_t i = 0;
        std::int64_t start = 1;
        if (parts.size() == 3) start = number_in(expanded(parts[i++]));
        if (parts.size() < 2) throw Fault{2051, ""};
        const std::string in = text_item(parts[i]), what = text_item(parts[i + 1]);
        if (start < 1 || start > static_cast<std::int64_t>(in.size()) + 1) throw Fault{2091, ""};
        const std::size_t at = in.find(what, static_cast<std::size_t>(start - 1));
        define_number(name, at == std::string::npos || what.empty() ? 0 : static_cast<std::int64_t>(at) + 1, true);
        list_value(name, false);
        return true;
    }
    if (how == "substr") {
        const std::string in = text_item(parts[0]);
        const std::int64_t start = parts.size() > 1 ? number_in(expanded(parts[1])) : 1;
        const std::int64_t rest_of = static_cast<std::int64_t>(in.size()) - start + 1;
        const std::int64_t length = parts.size() > 2 ? number_in(expanded(parts[2])) : rest_of;
        if (start < 1 || length < 0 || length > rest_of) throw Fault{2091, ""};
        define_text(name, in.substr(static_cast<std::size_t>(start - 1), static_cast<std::size_t>(length)));
        list_value(name, false);
        return true;
    }
    return false;
}

std::vector<std::string> Assembler::text_items(std::string_view list) {
    std::vector<std::string> out;
    for (const std::string_view one : at_commas(list)) out.push_back(text_item(one));
    return out;
}

// <text>, %number, a text's name, or a macro that gives one.
std::string Assembler::text_item(std::string_view item) {
    item = trimmed(item);
    if (item.empty()) return {};
    if (item.front() == '<') {
        const std::size_t end = end_of_literal(item, 0);
        if (end != item.size()) throw Fault{2045, ""};
        return text_of_literal(item.substr(1, item.size() - 2));
    }
    if (item.front() == '%') {
        const std::string text = expanded(trimmed(item.substr(1)));
        try {
            return in_radix(number_in(text), radix_);
        } catch (const Fault&) {
            return text;                    // (a text's name behind it: what that says)
        }
    }
    if (const auto text = known_text(item)) return expanded(*text);
    return expanded(item);
}

// What a name says that is a text of its own or one of the assembler's.
std::optional<std::string> Assembler::known_text(std::string_view name) {
    if (Symbol* const s = find_defined(name)) return s->kind == Symbol::Kind::Text ? std::optional(s->text) : std::nullopt;
    if (name.empty() || name.front() != '@' || name.size() < 4) return std::nullopt;
    const std::string small = in_small(name);
    const auto file_name = [](std::string_view path) {
        const std::size_t slash = path.find_last_of("/\\:");
        return path.substr(slash == std::string_view::npos ? 0 : slash + 1);
    };
    const auto is_memory_model = [&](Model a, Model b, Model c) { return model_ == a || model_ == b || model_ == c; };
    if (small == "@curseg") return segment_ != nullptr ? segment_->name : std::string();
    if (small == "@version") return "611";
    if (small == "@wordsize") return is_wide() ? "4" : "2";
    if (small == "@line") return std::to_string(source_ != nullptr ? source_->line : 0);
    if (small == "@filecur") {
        for (const Source* s = source_; s != nullptr; s = s->caller)
            if (s->file != nullptr) return *s->file;
        return settings_.source_name;
    }
    if (small == "@filename") {
        const std::string_view all = file_name(settings_.source_name);
        return in_capitals(all.substr(0, all.find('.')));
    }
    if (small == "@cpu") {
        constexpr int kLevels[] = {0x0101, 0x0103, 0x0107, 0x010F, 0x011F, 0x013F, 0x017F};
        return std::to_string(kLevels[std::clamp(cpu_, 0, 6)] | (is_privileged_ ? 0x80 : 0) | (cpu_ >= 3 ? 0x0C00 : cpu_ == 2 ? 0x0500 : 0x0100));
    }
    if (model_ == Model::None) return std::nullopt;
    const bool is_far_code = is_memory_model(Model::Medium, Model::Large, Model::Huge);
    if (small == "@model") return std::to_string(static_cast<int>(model_));
    if (small == "@interface") return std::to_string(static_cast<int>(language_));
    if (small == "@codesize") return is_far_code ? "1" : "0";
    if (small == "@datasize") return model_ == Model::Huge ? "2" : is_memory_model(Model::Compact, Model::Large, Model::Large) ? "1" : "0";
    if (small == "@data") return model_ == Model::Flat ? "FLAT" : "DGROUP";
    if (small == "@stack") return is_stack_far_ ? "STACK" : model_ == Model::Flat ? "FLAT" : "DGROUP";
    if (small == "@code") {
        if (model_ == Model::Tiny) return "DGROUP";
        std::string_view module_name = file_name(settings_.source_name);
        return is_far_code ? in_capitals(module_name.substr(0, module_name.find('.'))) + "_TEXT" : "_TEXT";
    }
    if (small == "@fardata") return model_ == Model::Flat ? "FLAT" : "FAR_DATA";
    if (small == "@fardata?") return model_ == Model::Flat ? "FLAT" : "FAR_BSS";
    return std::nullopt;
}

std::optional<std::string> Assembler::function_text(const std::string& small, std::string_view name, std::string_view arguments, bool& is_known) {
    is_known = true;
    if (small == "@catstr") {
        std::string all;
        for (const std::string& one : text_items(arguments)) all += one;
        return all;
    }
    const std::vector<std::string_view> parts = at_commas(arguments);
    if (small == "@sizestr") return in_radix(static_cast<std::int64_t>(text_item(arguments).size()), radix_);
    if (small == "@instr") {
        if (parts.size() != 3) throw Fault{2051, ""};
        const std::int64_t start = parts[0].empty() ? 1 : number_in(expanded(parts[0]));
        const std::string in = text_item(parts[1]), what = text_item(parts[2]);
        const std::size_t at = start < 1 ? std::string::npos : in.find(what, static_cast<std::size_t>(start - 1));
        return in_radix(at == std::string::npos || what.empty() ? 0 : static_cast<std::int64_t>(at) + 1, radix_);
    }
    if (small == "@substr") {
        if (parts.size() < 2) throw Fault{2051, ""};
        const std::string in = text_item(parts[0]);
        const std::int64_t start = number_in(expanded(parts[1]));
        const std::int64_t most = static_cast<std::int64_t>(in.size()) - start + 1;
        if (start < 1 || most < 0) throw Fault{2091, ""};
        const std::int64_t length = parts.size() > 2 && !parts[2].empty() ? number_in(expanded(parts[2])) : most;
        return in.substr(static_cast<std::size_t>(start - 1), static_cast<std::size_t>(std::clamp<std::int64_t>(length, 0, most)));
    }
    if (small == "@environ") return std::string();
    if (Symbol* const s = find_defined(name); s != nullptr && s->kind == Symbol::Kind::Macro) {
        const std::size_t listed = listing_ ? listing_->count() : 0;
        std::string result = call_macro(*s, arguments);
        if (listing_) listing_->put_before(listed);
        return result;
    }
    is_known = false;
    return std::nullopt;
}

std::string Assembler::expanded(std::string_view line, bool in_quotes, int depth) {
    if (depth > kDeepest) throw Fault{2123, ""};
    std::string out;
    for (std::size_t i = 0; i < line.size();) {
        const char c = line[i];
        if ((c == '"' || c == '\'') && !in_quotes) {
            const std::size_t end = end_of_quoted(line, i);
            out += line.substr(i, end - i);
            i = end;
            continue;
        }
        if (c >= '0' && c <= '9') {
            const std::size_t start = i;
            while (i < line.size() && is_in_name(line[i])) ++i;
            out += line.substr(start, i - start);
            continue;
        }
        if (!starts_name(c)) {
            out += c;
            ++i;
            continue;
        }
        const std::size_t start = i;
        while (i < line.size() && is_in_name(line[i])) ++i;
        const std::string_view name = line.substr(start, i - start);
        // (x.name is a field)
        if (start > 0 && line[start - 1] == '.') {
            out += name;
            continue;
        }
        std::size_t open = i;
        while (open < line.size() && is_blank(line[open])) ++open;
        if (open < line.size() && line[open] == '(' && (name.front() == '@' || find_defined(name) != nullptr)) {
            int nested = 0;
            std::size_t end = open;
            for (; end < line.size(); ++end) {
                if (line[end] == '"' || line[end] == '\'') end = end_of_quoted(line, end) - 1;
                else if (line[end] == '<') {
                    const std::size_t literal = end_of_literal(line, end);
                    if (literal != std::string_view::npos) end = literal - 1;
                } else if (line[end] == '(') ++nested;
                else if (line[end] == ')' && --nested == 0) break;
            }
            bool is_known = false;
            const auto text = end < line.size() ? function_text(in_small(name), name, line.substr(open + 1, end - open - 1), is_known) : std::nullopt;
            if (is_known) {
                out += text.value_or("");
                i = end + 1;
                continue;
            }
        }
        if (const auto text = known_text(name)) {
            // (a text that names itself stays)
            out += in_quotes || same_name(*text, name) ? *text : expanded(*text, false, depth + 1);
        } else {
            out += name;
        }
        // (`&` ends a name in a line that begins with %)
        if (in_quotes && i < line.size() && line[i] == '&') ++i;
    }
    return out;
}

// ---- Macros and loops

// The lines up to the ENDM that belongs to the statement just read.
std::vector<std::string> Assembler::take_body() {
    std::vector<std::string> out;
    int depth = 0;
    for (Source& s = *source_; s.next < s.lines->size();) {
        const std::string& line = (*s.lines)[s.next++];
        if (listing_) listing_->add(line, origin_now(false));
        std::string_view rest = trimmed(line);
        // (a name may still be in parts here: VxD_&&name&&_SEG)
        const auto part = [&] {
            const auto end = static_cast<std::size_t>(std::ranges::find_if(rest, [](char c) { return !is_in_name(c) && c != '&'; }) - rest.begin());
            if (end == 0) return in_small(take_word(rest));
            const std::string_view word = rest.substr(0, end);
            rest = trimmed(rest.substr(end));
            return in_small(word.substr(std::min(word.find_first_not_of('&'), end)));   // (X &MACRO, too)
        };
        std::string first = part();
        if (first == "%") first = part();   // (% FOR ...)
        const std::string second = part();
        if (first == "endm" && depth-- == 0) return out;
        if (second == "macro" || is_among(kLoops, std::string_view(first))) ++depth;
        // (what stands behind ;; is not kept)
        std::string_view kept = line;
        const std::string_view shown = without_comment(kept);
        if (kept.substr(shown.size()).starts_with(";;")) kept = shown;
        out.emplace_back(kept);
    }
    throw Fault{1007, ""};
}

void Assembler::define_macro(const std::string& name, std::string_view parameters) {
    auto macro = std::make_shared<Macro>();
    if (!trimmed(parameters).empty()) {
        for (const std::string_view one : at_commas(parameters)) {
            if (one.empty()) continue;
            Macro::Parameter p;
            std::string_view rest = one;
            p.name = std::string(take_word(rest));
            if (rest.starts_with(":=")) {
                p.usual = text_item(rest.substr(2));
            } else if (rest.starts_with(':')) {
                rest.remove_prefix(1);
                const std::string what = in_small(trimmed(rest));
                p.is_required = what == "req";
                p.takes_rest = what == "vararg" || what == "varargml";
                if (!p.is_required && !p.takes_rest) throw Fault{2008, what};
            }
            macro->parameters.push_back(std::move(p));
        }
    }
    macro->lines = take_body();
    // LOCAL lines stand first.
    while (!macro->lines.empty()) {
        std::string_view rest = trimmed(without_comment(macro->lines.front()));
        if (rest.empty() && macro->lines.size() > 1) {
            macro->first_lines.push_back(macro->lines.front());
            macro->lines.erase(macro->lines.begin());
            continue;
        }
        if (in_small(take_word(rest)) != "local") break;
        for (const std::string_view local : at_commas(rest)) macro->locals.emplace_back(local);
        macro->first_lines.push_back(macro->lines.front());
        macro->lines.erase(macro->lines.begin());
    }
    for (const std::string& line : macro->lines) {
        std::string_view rest = line;
        if (in_small(take_word(rest)) == "exitm" && !trimmed(without_comment(rest)).empty()) macro->is_function = true;
    }
    Symbol& s = symbol(name);
    s.kind = Symbol::Kind::Macro;
    s.pass = pass_;
    s.macro = std::move(macro);
}

std::vector<std::string> Assembler::arguments_of(std::string_view text, std::size_t limit, bool are_blanks_ends) {
    std::vector<std::string> out;
    text = trimmed(text);
    if (text.empty()) return out;
    for (std::size_t i = 0; i <= text.size();) {
        while (i < text.size() && is_blank(text[i])) ++i;
        if (out.size() + 1 == limit) {      // (the last takes the rest)
            out.emplace_back(text.substr(i));
            return out;
        }
        std::string one;
        if (i < text.size() && text[i] == '%') {
            std::size_t end = i + 1;
            for (int depth = 0; end < text.size() && (text[end] != ',' || depth > 0) && !(are_blanks_ends && depth == 0 && is_blank(text[end])); ++end) {
                if (text[end] == '"' || text[end] == '\'') end = end_of_quoted(text, end) - 1;
                else if (text[end] == '(' || text[end] == '<') ++depth;
                else if (text[end] == ')' || text[end] == '>') --depth;
            }
            one = text_item(text.substr(i, end - i));
            i = end;
        } else {
            int depth = 0;
            while (i < text.size() && (text[i] != ',' || (depth > 0 && !are_blanks_ends))) {
                const char c = text[i];
                if (are_blanks_ends && is_blank(c)) break;      // (MASM 5: a blank ends one, wherever it is)
                if (c == '"' || c == '\'') {
                    const std::size_t end = end_of_quoted(text, i);
                    one += text.substr(i, end - i);
                    i = end;
                } else if (c == '<') {
                    const std::size_t end = end_of_literal(text, i);
                    if (end == std::string_view::npos) throw Fault{2045, ""};
                    one += text_of_literal(text.substr(i + 1, end - i - 2));
                    i = end;
                } else if (c == '!' && i + 1 < text.size()) {
                    one += text[i + 1];
                    i += 2;
                } else if (starts_name(c)) {        // a macro that gives a text is called now
                    const std::size_t start = i;
                    while (i < text.size() && is_in_name(text[i])) ++i;
                    const std::string_view name = text.substr(start, i - start);
                    const Symbol* const s = i < text.size() && text[i] == '(' ? find_defined(name) : nullptr;
                    if (i < text.size() && text[i] == '(' && (name.front() == '@' || (s != nullptr && s->kind == Symbol::Kind::Macro && s->macro->is_function))) {
                        std::size_t end = i;
                        for (int nested = 0; end < text.size(); ++end) {
                            if (text[end] == '(') ++nested;
                            else if (text[end] == ')' && --nested == 0) break;
                        }
                        one += expanded(text.substr(start, std::min(end + 1, text.size()) - start));
                        i = std::min(end + 1, text.size());
                    } else {
                        one += name;
                    }
                } else {
                    if (c == '(') ++depth;
                    if (c == ')' && depth > 0) --depth;
                    one += c;
                    ++i;
                }
            }
            one = std::string(trimmed(one));
        }
        out.push_back(std::move(one));
        while (i < text.size() && is_blank(text[i])) ++i;
        if (i >= text.size()) break;
        if (text[i] == ',') ++i;
    }
    return out;
}

// A line with the arguments in place of the parameters: a name alone, or (in quotes too) one joined with &.
std::string Assembler::filled_in(const std::string& line, const std::vector<std::pair<std::string, std::string>>& values) const {
    std::string out;
    char quote = 0;
    // (as many of them as there are: a loop within a macro has them doubled)
    const auto behind_joins = [&](std::size_t at) {
        while (at < line.size() && line[at] == '&') ++at;
        return at;
    };
    for (std::size_t i = 0; i < line.size();) {
        const char c = line[i];
        if (quote == 0 && c == ';') {
            out += std::string_view(line).substr(i);
            break;
        }
        if (c == '"' || c == '\'') {
            if (quote == 0 && line.find(c, i + 1) != std::string::npos) quote = c;
            else if (quote == c) quote = 0;
        }
        if (c >= '0' && c <= '9') {
            while (i < line.size() && is_in_name(line[i])) out += line[i++];
            if (quote == 0 && i < line.size() && line[i] == '&' && i + 1 < line.size() && starts_name(line[i + 1])) ++i;
            continue;
        }
        if (!starts_name(c)) {
            // (& before a parameter)
            if (const std::size_t start = behind_joins(i); c == '&' && start < line.size() && starts_name(line[start])) {
                std::size_t end = start;
                while (end < line.size() && is_in_name(line[end])) ++end;
                const std::string_view name = std::string_view(line).substr(start, end - start);
                if (std::ranges::any_of(values, [&](const auto& v) { return same_name(v.first, name); })) {
                    for (const auto& [p, value] : values) {
                        if (!same_name(p, name)) continue;
                        out += value;
                        break;
                    }
                    i = behind_joins(end);
                    continue;
                }
            }
            out += c;
            ++i;
            continue;
        }
        const std::size_t start = i;
        while (i < line.size() && is_in_name(line[i])) ++i;
        const std::string_view name = std::string_view(line).substr(start, i - start);
        const bool is_joined = i < line.size() && line[i] == '&';
        const auto known = std::ranges::find_if(values, [&](const auto& v) { return same_name(v.first, name); });
        if (known == values.end() || (quote != 0 && !is_joined)) {
            out += name;
            continue;
        }
        out += known->second;
        i = behind_joins(i);
    }
    return out;
}

std::string Assembler::call_macro(const Symbol& symbol, std::string_view text) {
    const std::shared_ptr<const Macro> macro = symbol.macro;       // (it may define itself anew)
    std::vector<std::pair<std::string, std::string>> values;
    const bool takes_rest = !macro->parameters.empty() && macro->parameters.back().takes_rest;
    const std::vector<std::string> given = arguments_of(text, takes_rest ? macro->parameters.size() : SIZE_MAX, has_old_macros_);
    if (given.size() > macro->parameters.size()) warn(4006, "");
    for (std::size_t i = 0; i < macro->parameters.size(); ++i) {
        const Macro::Parameter& p = macro->parameters[i];
        std::string value = i < given.size() ? given[i] : std::string();
        if (value.empty()) {
            if (p.is_required) throw Fault{2125, p.name};
            value = p.usual;
        }
        values.emplace_back(p.name, std::move(value));
    }
    for (const std::string& local : macro->locals) values.emplace_back(local, std::format("??{:04X}", macro_labels_++));
    std::vector<std::string> lines;
    lines.reserve(macro->lines.size());
    for (const std::string& line : macro->lines) lines.push_back(filled_in(line, values));
    Source inner;
    inner.lines = &lines;
    inner.is_macro = true;
    if (listing_) {
        Listing::Origin origin = origin_now(false);
        ++origin.depth;
        for (const std::string& line : macro->first_lines) listing_->add(line, origin);
    }
    play(inner);
    return inner.result;
}

void Assembler::loop_statement(std::string_view line) {
    std::string_view rest = line;
    const std::string how = in_small(take_word(rest));
    const std::vector<std::string> body = take_body();
    // (each round tells whether there is another: EXITM ends them)
    const auto round = [&](std::vector<std::pair<std::string, std::string>> values) {
        std::vector<std::string> lines;
        std::size_t first = 0;
        for (; first < body.size(); ++first) {      // LOCAL
            std::string_view l = trimmed(without_comment(body[first]));
            if (in_small(take_word(l)) != "local") break;
            for (const std::string_view local : at_commas(l)) values.emplace_back(std::string(local), std::format("??{:04X}", macro_labels_++));
        }
        for (std::size_t i = first; i < body.size(); ++i) lines.push_back(filled_in(body[i], values));
        Source inner;
        inner.lines = &lines;
        play(inner);
        return !inner.is_left && !has_ended_;
    };
    if (how == "rept" || how == "repeat") {
        const std::int64_t count = number_in(expanded(rest));
        for (std::int64_t i = 0; i < count; ++i)
            if (!round({})) break;
        return;
    }
    if (how == "while") {
        for (int i = 0; number_in(expanded(rest)) != 0; ++i) {
            if (i > 0xFFFFF) throw Fault{2123, ""};
            if (!round({})) break;
        }
        return;
    }
    const std::size_t comma = rest.find(',');
    if (comma == std::string_view::npos) throw Fault{2008, how};
    std::string_view parameter = trimmed(rest.substr(0, comma));
    const std::string name(take_word(parameter));
    std::string usual;
    if (parameter.starts_with(":=")) usual = text_item(parameter.substr(2));
    std::string_view list = trimmed(rest.substr(comma + 1));
    std::string text;
    if (list.starts_with('<')) {
        const std::size_t end = end_of_literal(list, 0);
        if (end == std::string_view::npos) throw Fault{2045, ""};
        text = std::string(list.substr(1, end - 2));
    } else {
        text = text_item(list);
    }
    if (how == "forc" || how == "irpc") {
        for (const char c : text_of_literal(text))
            if (!round({{name, std::string(1, c)}})) break;
        return;
    }
    std::vector<std::string> each = arguments_of(text, SIZE_MAX, false);
    for (std::string& one : each) {
        if (one.empty()) one = usual;
        if (!round({{name, one}})) break;
    }
    return;
}

void Assembler::include_file(std::string_view name) {
    std::string file = expanded(name);
    if (file.starts_with('<') && file.ends_with('>')) file = file.substr(1, file.size() - 2);
    auto known = files_.find(file);
    if (known == files_.end()) {
        std::optional<std::string> text = read_file_(file);
        std::string found = file;
        for (const std::string& folder : settings_.include_folders) {
            if (text) break;
            found = folder + (folder.empty() || folder.ends_with('\\') || folder.ends_with('/') ? "" : "/") + file;
            text = read_file_(found);
        }
        if (!text) {
            has_ended_ = true;
            throw Fault{1000, file};
        }
        included_.push_back(found);
        known = files_.emplace(file, lines_of(*text)).first;
    }
    Source inner;
    inner.lines = &known->second;
    inner.file = &known->first;
    play(inner);
    if (listing_) {                         // (an empty line stands where the file ends)
        Listing::Origin origin = origin_now(false);
        origin.is_included = true;
        listing_->add("", origin);
    }
}

bool Assembler::assemble(const std::string& text) {
    const std::vector<std::string> lines = lines_of(text);
    constexpr int kMostPasses = 60;
    for (pass_ = 1; pass_ <= kMostPasses; ++pass_) {
        has_moved_ = pass_ == 1;
        messages_.clear();
        one_pass(lines);
        if (!has_moved_) break;
    }
    if (has_moved_) messages_.push_back({settings_.source_name, 0, 1010, "the places of names do not settle"});
    return std::ranges::none_of(messages_, &Message::is_error);
}

}  // namespace cb::build::own_masm
