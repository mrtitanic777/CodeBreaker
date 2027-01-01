#include "build/front/parser.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <string_view>
#include <utility>

#include "build/front/cplusplus/representations.hpp"
#include "build/front/literals.hpp"
#include "build/front/pragma_form.hpp"
#include "build/front/source.hpp"
#include "build/front/warnings.hpp"

namespace cb::build::front {

Parser::Parser(Unit& unit, TokenList tokens, CppParts* cpp)
    : unit_(unit), tokens_(std::move(tokens)), cpp_(cpp), words_(unit.arena, unit.target), expressions_(unit), scope_(unit.file_scope), packing_(unit.target.packing) {
    end_ = static_cast<std::uint32_t>(tokens_.tokens.size() - 1);
    end_token_ = tokens_.tokens.back();
    if (end_ > 0) end_token_.at = tokens_.tokens[end_ - 1].at;
    options_.favour_size = unit.target.favours_size;
    options_.optimizes = unit.target.optimizes;
    options_.keeps_frame = unit.target.keeps_frame;
    options_.checks_stack = unit.target.checks_stack;
    if (!unit.target.is_cpp() && !unit.target.is_16()) {       // (the compiler knows void *_alloca() without a declaration)
        FunctionType type;
        type.result = unit.types.pointer_to(unit.types.basic(TypeKind::Void));
        type.has_prototype = false;
        type.convention = Convention::Cdecl;                   // (with /Gz and /Gr too: any other is a redefinition)
        auto* const f = make<FunctionDeclaration>(Position{});
        f->name = unit.arena.name("_alloca");
        f->type = unit.types.function(type);
        f->storage = Storage::Extern;
        unit.file_scope->add(f);
    }
    unit.diagnostics.begin_again();
    at_ = UINT32_MAX;
    next();
}

void Parser::next() {
    const std::size_t taken = at_ == UINT32_MAX ? 0 : at_ + 1;      // (a #pragma behind what is taken now holds for what follows)
    for (++at_; at_ < end_ && tokens_.tokens[at_].kind == TokenKind::Pragma; ++at_) {
        if (at_ < furthest_) continue;
        // (a #pragma warning before it holds for it already, but not for what is still being read)
        const std::size_t before = unit_.diagnostics.treatments();
        unit_.diagnostics.go_to(unit_.diagnostics.treatments_at(at_));
        pragma(tokens_.pragmas[tokens_.tokens[at_].value]);
        unit_.diagnostics.go_to(before);
    }
    if (at_ < end_ && words_.of(tokens_.tokens[at_]) == Word::Obsolete) {
        if (at_ >= furthest_) of_obsolete_word(tokens_.tokens[at_]);
        furthest_ = std::max(furthest_, at_ + 1);
        return next();
    }
    if (at_ < furthest_) return;
    furthest_ = at_;
    unit_.diagnostics.reach(taken, at_);
}

const Token& Parser::peek(std::size_t ahead) const {
    std::uint32_t i = at_;
    for (;; ++i) {
        if (i >= end_) return end_token_;
        if (tokens_.tokens[i].kind == TokenKind::Pragma) continue;
        if (ahead-- == 0) return tokens_.tokens[i];
    }
}

void Parser::of_obsolete_word(const Token& t) {
    const std::string what = "nonstandard extension used : '" + *t.text + "' is an obsolete keyword";
    if (unit_.target.version >= 1000 && t.text->ends_with("export")) unit_.diagnostics.warning(t.at, 4236, 1, what + ", see documentation for __declspec(dllexport)");
    else unit_.diagnostics.error(t.at, 4226, what);
}

Token Parser::take() {
    const Token t = peek();
    if (at_ < end_) next();
    return t;
}

bool Parser::accept(Mark m) {
    if (!at(m)) return false;
    next();
    return true;
}
bool Parser::accept(Word w) {
    if (!at(w)) return false;
    next();
    return true;
}
bool Parser::expect(Mark m) {
    if (accept(m)) return true;
    const Token& t = peek();
    unit_.diagnostics.error(t.at, 2143, "syntax error : missing '" + std::string(front::text_of(m)) + "' before '" + (t.is_end() ? "end of file" : *t.text) + "'");
    return false;
}

void Parser::syntax_error() {
    const Token& t = peek();
    if (t.is_end()) {
        // (or only the end of what stands in parentheses, when that is read again)
        const bool is_of_file = end_ + 1 >= tokens_.tokens.size() || !tokens_.tokens[end_].text;
        if (is_of_file) unit_.diagnostics.fatal(t.at, 1004, "unexpected end of file found");
        unit_.diagnostics.error(tokens_.tokens[end_].at, 2059, "syntax error : '" + *tokens_.tokens[end_].text + "'");
        return;
    }
    if (at_name()) unit_.diagnostics.error(t.at, 2061, "syntax error : identifier '" + *t.text + "'");
    else unit_.diagnostics.error(t.at, 2059, "syntax error : '" + *t.text + "'");
}

void Parser::skip_to_end_of_declaration() {
    while (!peek().is_end()) {
        if (accept(Mark::Semicolon)) return;
        if (at(Mark::RightBrace)) return;
        if (at(Mark::LeftBrace)) {
            skip_brackets();
            if (!at(Mark::Semicolon)) return;
        } else {
            next();
        }
    }
}

TokenRange Parser::skip_brackets() {
    const std::uint32_t first = at_;
    int depth = 0;
    do {
        const Token t = take();
        if (t.is_end()) unit_.diagnostics.fatal(t.at, 1004, "unexpected end of file found");
        if (t.is(Mark::LeftParenthesis) || t.is(Mark::LeftBracket) || t.is(Mark::LeftBrace)) ++depth;
        if (t.is(Mark::RightParenthesis) || t.is(Mark::RightBracket) || t.is(Mark::RightBrace)) --depth;
    } while (depth > 0);
    // (`at_` may be behind pragmas that follow; they are none of these tokens)
    std::uint32_t last = at_;
    while (last > first && tokens_.tokens[last - 1].kind == TokenKind::Pragma) --last;
    return {first, last};
}

Parser::Replay::Replay(Parser& parser, TokenRange tokens) : parser_(parser), at_(parser.at_), end_(parser.end_) {
    parser_.at_ = tokens.first;
    parser_.end_ = tokens.last;
    while (parser_.at_ < parser_.end_ && parser_.tokens_.tokens[parser_.at_].kind == TokenKind::Pragma) ++parser_.at_;
}
Parser::Replay::~Replay() {
    parser_.at_ = at_;
    parser_.end_ = end_;
}

Declaration* Parser::find(Name name) const {
    if (cpp_ != nullptr) return cpp_->find(*this, name);
    for (const Scope* s = scope_; s != nullptr; s = s->outer())
        if (Declaration* d = s->find(name)) return d;
    return nullptr;
}
Declaration* Parser::find_tag(Name name) const {
    if (cpp_ != nullptr) return cpp_->find_tag(*this, name);
    for (const Scope* s = scope_; s != nullptr; s = s->outer())
        if (Declaration* d = s->find_tag(name)) return d;
    return nullptr;
}

Expression* Parser::converted(Expression* e, QualifiedType to, Expressions::For why) {
    if (cpp_ != nullptr)
        if (Expression* made = cpp_->convert(*this, e, to, why)) return made;
    return expressions_.convert(e, to, why);
}
Expression* Parser::whole(Expression* e) { return cpp_ != nullptr ? cpp_->full(*this, e) : e; }
Expression* Parser::tested(Expression* e) { return expressions_.test(cpp_ != nullptr ? cpp_->test(*this, e) : e); }

int Parser::numbered(int names) {
    const int first = next_number_;
    next_number_ += names;
    return first;
}

void Parser::parse_unit() {
    const bool is_empty = peek().is_end();
    while (!peek().is_end()) parse_external_declaration();
    if (is_empty && !unit_.target.is_cpp() && unit_.target.version < 1000) {
        unit_.diagnostics.warning(unit_.target.is_16() ? peek().at : Position{}, 4206, 4, "nonstandard extension used : translation unit is empty");
    }
    unit_.diagnostics.finish();
    end_of_unit();
}

// A static or inline function nobody named is left out. Measured with 1.52c, 2.0 and 4.0: a name in a function that is itself left out counts,
// and so does its own name in its own body. An inline function that is declared extern stays: another file may call it.
void Parser::leave_out_unused_functions(std::span<ValueDeclaration* const> written) {
    std::vector<const FunctionDeclaration*> left_out = cpp_ != nullptr ? cpp_->unused_members() : std::vector<const FunctionDeclaration*>();
    for (ValueDeclaration* const d : written) {
        const auto* const f = as<FunctionDeclaration>(d);
        if (f == nullptr || f->is_used || f->storage == Storage::Extern || (f->of != nullptr && (!f->is_inline || f->is_virtual || f->of->attributes.is_export)) || f->name == nullptr || f->attributes.is_export || (f->storage != Storage::Static && !f->is_inline)) continue;
        std::erase(unit_.defined, d);
        if (std::ranges::find(left_out, f) == left_out.end()) left_out.push_back(f);
    }
    std::ranges::stable_sort(left_out, {}, &FunctionDeclaration::order);
    const Position at = tokens_.tokens.empty() ? Position{} : tokens_.tokens.back().at;
    const Warnings warn_of(unit_);
    for (const FunctionDeclaration* const f : left_out) warn_of.of_unused_function(*f, at);
    warn_of.say_held();
}

void Parser::end_of_unit() {
    const std::vector<ValueDeclaration*> written = unit_.defined;
    if (cpp_ != nullptr) cpp_->end_of_unit(*this);
    leave_out_unused_functions(written);
    for (ValueDeclaration* d : unit_.defined) {
        // `int a[];` that nobody finished has one element
        const auto* a = as<ArrayType>(d->type.type);
        if (a != nullptr && !a->count && a->bound == nullptr) d->type.type = unit_.types.array_of(a->element, 1);
    }
}

// A pragma names a segment. (Measured with 1.52c; for 32 bits Microsoft has no classes, and nobody asks what they are called.)
void Parser::name_segment(Position at, Name name, NamedSegment::Kind kind, Name class_name) {
    using Kind = NamedSegment::Kind;
    if (name == nullptr || (!unit_.target.is_16() && !unit_.target.in_omf)) return;
    const auto keeps = [&] { unit_.diagnostics.warning(at, 4613, 1, "'" + *name + "' : class of segment cannot be changed"); };
    // (the usual ones have a class already)
    static constexpr std::array<std::pair<std::string_view, std::string_view>, 5> kUsual{{{"_CODE", "CODE"}, {"_DATA", "DATA"}, {"_CONST", "CONST"}, {"CONST", "CONST"}, {"_BSS", "BSS"}}};
    if (const auto usual = std::ranges::find(kUsual, std::string_view(*name), &std::pair<std::string_view, std::string_view>::first); usual != kUsual.end()) {
        if (class_name != nullptr && *class_name != usual->second) keeps();
        return;
    }
    NamedSegment& s = unit_.segment(name);
    if (s.kind == Kind::Unknown) s.kind = kind;
    else if (s.kind != kind && unit_.target.is_16()) unit_.diagnostics.error(at, kind == Kind::Data ? 2194 : 2195, "'" + *name + "' : is a " + (kind == Kind::Data ? "text" : "data") + " segment");
    if (class_name == nullptr) return;
    if (s.class_name == nullptr) s.class_name = class_name->empty() ? unit_.arena.name(kind == Kind::Data ? "FAR_DATA" : "CODE") : class_name;
    else if (s.class_name != class_name) keeps();
}

void Parser::pragma(const Pragma& p) {
    const std::string& name = *p.tokens[0].text;
    std::size_t i = 1;
    const auto is = [&](Mark m) { return i < p.tokens.size() && p.tokens[i].is(m); };
    // The words, numbers and texts in the parentheses, without their commas.
    std::vector<Token> given;
    std::size_t before_comma = 0, before_second = 0;        // so many of them stand before the first comma, and before the second
    if (is(Mark::LeftParenthesis))
        for (++i; i < p.tokens.size() && !is(Mark::RightParenthesis); ++i) {
            if (is(Mark::Comma)) {
                if (before_comma == 0) before_comma = given.size();
                else if (before_second == 0) before_second = given.size();
            } else given.push_back(p.tokens[i]);
        }
    if (before_comma == 0) before_comma = given.size();
    if (before_second == 0) before_second = given.size();
    const auto text = [&](std::size_t n) -> std::string {
        if (n >= given.size()) return {};
        return given[n].kind == TokenKind::Text ? read_characters(unit_, *given[n].text, p.at).bytes : *given[n].text;
    };
    const auto refused = [&] { unit_.diagnostics.error(p.at, 1001, "not compiled: #pragma " + name); };
    const auto segment = [&]() -> Name {
        std::string all;                // (texts that stand beside each other are one)
        for (std::size_t n = 0; n < before_comma; ++n) all += text(n);
        return given.empty() ? nullptr : unit_.arena.name(all);
    };
    const auto segment_class = [&]() -> Name {
        std::string all;
        for (std::size_t n = before_comma; n < before_second; ++n) all += text(n);
        return given.size() == before_comma ? nullptr : unit_.arena.name(all);
    };
    const auto is_on = [&](std::size_t n) { return text(n) == "on" || text(n) == "+"; };

    if (name == "warning") return;       // (the preprocessor has seen to it)
    if (!is_well_written(unit_, p)) return;
    if (name == "pack") {
        if (text(0) == "pop" && packings_.empty()) unit_.diagnostics.warning(p.at, 4161, 3, "#pragma pack(pop...) : more pops than pushes");
        Name label = nullptr;
        std::optional<int> size;
        const bool pushes = text(0) == "push", pops = text(0) == "pop";
        for (std::size_t n = pushes || pops ? 1 : 0; n < given.size(); ++n) {
            if (given[n].kind == TokenKind::Number) size = static_cast<int>(read_number(unit_, *given[n].text, p.at).integer);
            else label = given[n].text;
        }
        if (size && *size != 1 && *size != 2 && *size != 4 && *size != 8 && *size != 16) {
            unit_.diagnostics.warning(p.at, 4086, 1, "expected pragma parameter to be '1', '2', '4', '8', or '16'");
            return;
        }
        if (pushes) packings_.emplace_back(label, packing_);
        if (pops && !packings_.empty()) {
            while (label != nullptr && packings_.size() > 1 && packings_.back().first != label) packings_.pop_back();
            packing_ = packings_.back().second;
            packings_.pop_back();
        }
        if (size) packing_ = *size;
        else if (!pushes && !pops) packing_ = unit_.target.packing;
    } else if (name == "alloc_text") {
        for (std::size_t n = 1; n < given.size(); ++n) {
            if (cpp_ == nullptr && !unit_.target.is_rebuild && find(given[n].text) == nullptr) unit_.diagnostics.error(p.at, 2157, std::format("'{}' : must be declared before use in pragma list", *given[n].text));
            placed_.push_back({given[n].text, segment()});
        }
        name_segment(p.at, segment(), NamedSegment::Kind::Code, nullptr);
    } else if (name == "code_seg") {
        code_segment_ = segment();
        name_segment(p.at, code_segment_, NamedSegment::Kind::Code, segment_class());
    } else if (name == "data_seg") {
        data_segment_ = segment();
        name_segment(p.at, data_segment_, NamedSegment::Kind::Data, segment_class());
    } else if (name == "const_seg") {
        constant_segment_ = segment();
    } else if (name == "bss_seg") {
        zero_segment_ = segment();
    } else if (name == "intrinsic" || name == "function") {
        for (const Token& t : given) intrinsics_[t.text] = name == "intrinsic";
    } else if (name == "check_stack") {
        // check_stack(on), check_stack(off), check_stack(), and + or - without parentheses
        options_.checks_stack = p.tokens.size() > 1 && p.tokens[1].is(Mark::Plus) ? true : p.tokens.size() > 1 && p.tokens[1].is(Mark::Minus) ? false : given.empty() ? unit_.target.checks_stack : is_on(0);
    } else if (name == "optimize") {
        const std::string letters = text(0);
        if (letters.empty()) {
            options_.optimizes = is_on(1);
        } else {
            for (const char c : letters) {
                if (c == 's') options_.favour_size = is_on(1);
                if (c == 't') options_.favour_size = !is_on(1);
                if (c == 'y') options_.keeps_frame = !is_on(1);
                if (c == 'p' && is_on(1) && !unit_.target.exact_floats && !unit_.target.is_16()) refused();
            }
        }
    } else if (name == "auto_inline") {
        options_.expands_by_itself = given.empty() || is_on(0);
    } else if (name == "inline_recursion") {
        options_.expands_recursion = !given.empty() && is_on(0);
    } else if (name == "inline_depth") {
        const bool is_given = !given.empty() && given[0].kind == TokenKind::Number;
        options_.inline_depth = is_given ? static_cast<int>(std::min<std::uint64_t>(read_number(unit_, *given[0].text, p.at).integer, 255)) : FunctionDeclaration::Options{}.inline_depth;
    } else if (name == "aux") {
        parse_call_rules(p);
    } else if (name == "returns_twice" && unit_.target.is_rebuild) {
        for (const Token& t : given) unit_.return_twice.push_back(t.text);
    } else if (name == "comment") {
        const std::string what = text(0);
        using Kind = LinkerComment::Kind;
        const Kind kind = what == "lib" ? Kind::Library : what == "user" ? Kind::User : what == "compiler" ? Kind::Compiler : what == "exestr" ? Kind::Executable : Kind::Linker;
        std::string all;
        for (std::size_t n = 1; n < given.size(); ++n) all += text(n);     // (texts that stand beside each other)
        unit_.comments.push_back({kind, all});
    } else if (name == "message") {
        // (the preprocessor has said it)
    } else if (name == "check_pointer") {
        if (is_on(0)) refused();
    } else if (name == "init_seg") {
        // Where the addresses of the functions stand that make this file's objects: the library calls them in the order of the segments.
        const bool is_16 = unit_.target.is_16();
        const std::string where = text(0);
        if (!unit_.target.is_cpp()) {
            unit_.diagnostics.warning(p.at, 4157, 1, "pragma was ignored by C compiler");
        } else if (unit_.initializers_segment != nullptr) {
            unit_.diagnostics.error(p.at, 2356, "initialization segment must not change during translation unit");
        } else if (!where.empty()) {
            const bool is_name = given[0].kind == TokenKind::Text;
            const char* const known = is_name ? nullptr : where == "compiler" ? (is_16 ? "XIFM" : ".CRT$XCC") : where == "lib" ? (is_16 ? "XIFL" : ".CRT$XCL") : where == "user" ? (is_16 ? "XIFU" : ".CRT$XCU") : nullptr;
            unit_.initializers_segment = known != nullptr ? unit_.arena.name(known) : segment();
            unit_.initializers_from = unit_.defined.size();
            if (known == nullptr) unit_.diagnostics.warning(p.at, 4075, 1, "initializers put in unrecognized initialization area");
            else if (where == "compiler") unit_.diagnostics.warning(p.at, 4074, 1, "initializers put in compiler reserved initialization area");
            else if (where == "lib") unit_.diagnostics.warning(p.at, 4073, 3, "initializers put in library initialization area");
        }
    } else if (name == "vtordisp" || name == "pointers_to_members") {
        std::vector<std::string> words;
        for (std::size_t n = 0; n < given.size(); ++n) words.push_back(text(n));
        if (!unit_.target.is_cpp()) unit_.diagnostics.warning(p.at, 4068, 1, "unknown pragma");
        else if (p.tokens.size() < 2 || !p.tokens[1].is(Mark::LeftParenthesis)) refused();
        else if (!(name == "vtordisp" ? cplusplus::read_vtordisp(unit_, words) : cplusplus::read_pointers_to_members(unit_, words, p.at))) refused();
    } else if (name == "same_seg") {
        unit_.diagnostics.warning(p.at, 4143, 1, "pragma 'same_seg' not supported; use __based allocation");
    } else {
        // Those of listings, and of how much is optimized, change nothing the program does.
        static constexpr std::array<std::string_view, 7> kOf16{"linesize", "loop_opt", "page", "pagesize", "skip", "subtitle", "title"};
        static constexpr std::array<std::string_view, 12> kHarmless{"linesize", "page", "pagesize", "skip", "subtitle", "title", "hdrstop", "component", "loop_opt", "native_caller", "setlocale", "message"};
        if (std::ranges::find(kHarmless, name) == kHarmless.end() || (!unit_.target.is_16() && std::ranges::find(kOf16, name) != kOf16.end())) unit_.diagnostics.warning(p.at, 4068, 1, "unknown pragma");
    }
}

}  // namespace cb::build::front
