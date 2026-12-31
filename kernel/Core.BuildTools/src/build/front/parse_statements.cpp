#include <algorithm>
#include <array>
#include <cctype>
#include <optional>
#include <string_view>
#include <utility>

#include "build/front/parser.hpp"
#include "build/front/warnings.hpp"

namespace cb::build::front {
namespace {

// The names of _asm that are none of C's.
bool is_register(const std::string& text) {
    static constexpr std::array<std::string_view, 32> kRegisters{"ax", "bx", "cx", "dx", "si", "di", "bp", "sp", "al", "ah", "bl", "bh", "cl", "ch", "dl", "dh", "cs", "ds", "es", "ss", "fs", "gs",
                                                                 "eax", "ebx", "ecx", "edx", "esi", "edi", "ebp", "esp", "st", "eip"};
    std::string lower = text;
    for (char& c : lower)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    for (const std::string_view r : kRegisters)
        if (lower == r) return true;
    return false;
}

// The words of _asm's operands: they are never names of C.
bool is_operator(const std::string& text) {
    static constexpr std::array<std::string_view, 32> kOperators{"ptr", "byte", "word", "dword", "fword", "qword", "tbyte", "offset", "seg", "short", "near", "far", "type", "size", "length", "mod", "and", "or", "xor", "not", "shl", "shr",
                                                                 "eq", "ne", "lt", "le", "gt", "ge", "high", "low", "cr0", "cr3"};
    std::string lower = text;
    for (char& c : lower)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return std::ranges::find(kOperators, std::string_view(lower)) != kOperators.end();
}

bool same_but_for_case(const std::string& a, const std::string& b) {
    const auto small = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; };
    return std::ranges::equal(a, b, {}, small, small);
}

bool is_sum_alone(const std::string& text) {
    static constexpr std::array<std::string_view, 6> kSums{"fadd", "fmul", "fsub", "fsubr", "fdiv", "fdivr"};
    return std::ranges::any_of(kSums, [&](std::string_view sum) { return same_but_for_case(text, std::string(sum)); });
}

// What may stand before the instruction, and nothing else: the word behind it is the instruction.
bool are_prefixes(std::string_view text) {
    static constexpr std::array<std::string_view, 6> kPrefixes{"rep", "repe", "repz", "repne", "repnz", "lock"};
    std::string word;
    for (const char c : text) {
        if (c != ' ') {
            word += c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
            continue;
        }
        if (std::ranges::find(kPrefixes, std::string_view(word)) == kPrefixes.end()) return false;
        word.clear();
    }
    return word.empty();
}

// The labels Microsoft's compiler makes to jump when the test holds, or when it does not.
int labels_of(const Expression* test, bool when) {
    if (const auto* u = as<UnaryExpression>(test); u != nullptr && u->op == UnaryOperator::Not) return labels_of(u->operand, !when);
    const auto* b = as<BinaryExpression>(test);
    if (b == nullptr || (b->op != BinaryOperator::LogicalAnd && b->op != BinaryOperator::LogicalOr)) return 0;
    if ((b->op == BinaryOperator::LogicalOr) == when) return labels_of(b->left, when) + labels_of(b->right, when);
    return 1 + labels_of(b->left, !when) + labels_of(b->right, when);
}

}  // namespace

void Parser::parse_function_body(FunctionDeclaration* f) {
    FunctionDeclaration* const before = std::exchange(function_, f);
    auto switches = std::exchange(switches_, {});
    auto labels = std::exchange(labels_, {});
    auto variables = std::exchange(variables_, {});
    const Warnings::Returns returns = std::exchange(returns_, {});
    const int blocks = std::exchange(blocks_, 0);
    const int loops = std::exchange(loops_, 0), breaks = std::exchange(breaks_, 0), tries = std::exchange(tries_, 0);
    // Whether it calls _alloca.
    Declaration* const alloca = unit_.target.is_16() ? nullptr : unit_.file_scope->find(unit_.arena.name("_alloca"));
    const bool was_called = alloca != nullptr && std::exchange(alloca->is_used, false);
    // The parameters and what is declared outermost are in one scope.
    Scope* const scope = new_scope(ScopeKind::Function, f);
    for (ParameterDeclaration* p : f->parameters) {
        if (p->name == nullptr && !unit_.target.is_cpp()) unit_.diagnostics.error(p->at, 2055, "expected formal parameter list, not a type list");
        scope->add(p);
    }
    {
        const InScope in(*this, scope);
        if (cpp_ != nullptr) cpp_->before_body(*this, f);
        f->options.treatments = unit_.diagnostics.treatments_ahead();       // (what is said of its code follows those that hold at its brace)
        if (at(Mark::LeftBrace)) f->body = parse_compound(scope);
        else expect(Mark::LeftBrace);
    }
    if (alloca != nullptr) {
        f->options.moves_stack = alloca->is_used;
        alloca->is_used |= was_called;
    }
    if (f->body != nullptr) {
        f->end = f->body->end;
        std::vector<const LabelDeclaration*> in_order;
        for (const auto& [name, label] : labels_) in_order.push_back(label);
        std::ranges::sort(in_order, {}, [](const LabelDeclaration* l) { return std::pair(l->at.line, l->at.column); });
        for (const LabelDeclaration* const l : in_order)
            if (!l->is_defined) unit_.diagnostics.error(l->at, 2094, "label '" + *l->name + "' was undefined");
        Warnings(unit_).of_end(*f, in_order, variables_, returns_);
    }
    function_ = before;
    switches_ = std::move(switches);
    labels_ = std::move(labels);
    variables_ = std::move(variables);
    returns_ = returns;
    blocks_ = blocks;
    loops_ = loops;
    breaks_ = breaks;
    tries_ = tries;
}

CompoundStatement* Parser::parse_compound(Scope* scope) {
    auto* out = make<CompoundStatement>(peek().at);
    if (!expect(Mark::LeftBrace)) return out;
    ++blocks_;
    out->scope = scope != nullptr ? scope : new_scope(ScopeKind::Block);
    const InScope in(*this, out->scope);
    while (!at(Mark::RightBrace)) {
        if (peek().is_end()) unit_.diagnostics.fatal(peek().at, 1004, "unexpected end of file found");
        const std::uint32_t start = at_;
        out->statements.push_back(parse_statement());
        if (at_ == start) next();       // (it was said that this does not belong here)
    }
    out->end = take().at;
    return out;
}

Statement* Parser::parse_declaration_statement() {
    auto* out = make<DeclarationStatement>(peek().at);
    const Specifiers s = parse_specifiers();
    if (at(Mark::Semicolon)) {
        if (VariableDeclaration* const v = cpp_ != nullptr ? cpp_->nameless_union(*this, s) : nullptr) {
            out->declarations.push_back(v);
            if (v->storage != Storage::Static) variables_.push_back(v);
        } else Warnings(unit_).of_empty_declaration(s.type, s.defined, peek().at);
        next();
        return out;
    }
    do {
        const Declarator d = parse_declarator(s, DeclaratorUse::Named);
        Declaration* const made = declare(s, d);
        if (made == nullptr) {
            skip_to_end_of_declaration();
            return out;
        }
        out->declarations.push_back(made);
        if (auto* v = as<VariableDeclaration>(made)) {
            if (cpp_ == nullptr || !cpp_->initialize(*this, v))
                if (accept(Mark::Assign)) parse_initializer_of(v);
            if (cpp_ == nullptr) Warnings(unit_).of_constant(*v);
            if (v->is_local && v->storage != Storage::Static && v->storage != Storage::Extern) variables_.push_back(v);
            if (v->is_local && unit_.types.size_of(v->type) == 0 && !v->type->is_error() && !v->type->is_dependent()) unit_.diagnostics.error(v->at, 2133, "'" + *v->name + "' : unknown size");
        }
    } while (accept(Mark::Comma));
    if (!expect(Mark::Semicolon)) skip_to_end_of_declaration();
    return out;
}

Expression* Parser::parse_test(bool jumps_when) {
    expect(Mark::LeftParenthesis);
    Expression* const e = whole(tested(parse_expression()));
    expect(Mark::RightParenthesis);
    numbered(labels_of(e, jumps_when));
    return e;
}

// What stands behind a label: there must be something, but for decompiled C.
Statement* Parser::labelled() {
    if (!at(Mark::RightBrace)) return parse_statement();
    if (unit_.target.is_rebuild) unit_.diagnostics.warning(peek().at, 2143, 1, "syntax error : missing ';' before '}'");
    else expect(Mark::Semicolon);
    return make<Statement>(peek().at, StatementKind::Empty);
}

Statement* Parser::parse_label_or_case() {
    const Position position = peek().at;
    const std::uint32_t position_of_case = at_;
    if (at(Word::Case) || at(Word::Default)) {
        auto* c = make<CaseStatement>(position, at(Word::Case) ? StatementKind::Case : StatementKind::Default);
        next();
        SwitchStatement* const around = switches_.empty() ? nullptr : switches_.back();
        if (around == nullptr) unit_.diagnostics.error(position, c->kind == StatementKind::Case ? 2046 : 2047, "illegal case or default");
        if (c->kind == StatementKind::Case) {
            const std::int64_t value = parse_constant();
            c->value = expressions_.integer(around != nullptr && around->value->type->is_integer() ? around->value->type.type : unit_.types.basic(TypeKind::Int), static_cast<std::uint64_t>(value), position);
        }
        // (cases that stand together have one label)
        if (c->kind == StatementKind::Default || around == nullptr || around->cases.empty() || behind_case_ != position_of_case) numbered();
        expect(Mark::Colon);
        if (c->kind == StatementKind::Case) behind_case_ = at_;
        if (around != nullptr) {
            for (const CaseStatement* other : around->cases) {
                const auto *a = as<IntegerExpression>(c->value), *b = as<IntegerExpression>(other->value);
                if (a != nullptr && b != nullptr ? a->value == b->value : c->value == nullptr && other->value == nullptr) unit_.diagnostics.error(position, a != nullptr ? 2196 : 2048, a != nullptr ? "case value already used" : "more than one default");
            }
            around->cases.push_back(c);
        }
        c->body = labelled();
        return c;
    }
    const Token name = take();
    next();     // :
    LabelDeclaration*& label = labels_[name.text];
    if (label == nullptr) {
        label = make<LabelDeclaration>(name.at);
        label->name = name.text;
        numbered();
    } else if (label->is_defined) {
        unit_.diagnostics.error(name.at, 2045, "'" + *name.text + "' : label redefined");
    }
    label->is_defined = true;
    auto* l = make<LabelStatement>(position);
    l->label = label;
    l->body = labelled();
    return l;
}

Position Parser::last_token() const {
    std::uint32_t i = at_;
    while (i > 0 && tokens_.tokens[i - 1].kind == TokenKind::Pragma) --i;
    return i == 0 ? Position{} : tokens_.tokens[i - 1].at;
}

Statement* Parser::parse_statement() {
    Statement* const s = parse_statement_alone();
    s->end = last_token();
    return s;
}

// In C++ a body without { } is a block all the same: what it declares is known and lives in it alone.
Statement* Parser::parse_body() {
    if (!unit_.target.is_cpp() || at(Mark::LeftBrace)) return parse_statement();
    const Position start = peek().at;
    ++blocks_;
    Scope* const scope = new_scope(ScopeKind::Block);
    const InScope in(*this, scope);
    Statement* const s = parse_statement();
    if (scope->all().empty()) return s;
    auto* const block = make<CompoundStatement>(start);
    block->scope = scope;
    block->statements.push_back(s);
    block->end = s->end;
    return block;
}

Statement* Parser::parse_statement_alone() {
    if (cpp_ != nullptr)
        if (Statement* s = cpp_->statement(*this)) return s;
    const Token t = peek();
    if (at(Mark::LeftBrace)) return parse_compound();
    if (accept(Mark::Semicolon)) return make<Statement>(t.at, StatementKind::Empty);
    if (at(Word::Case) || at(Word::Default) || (at_name() && peek(1).is(Mark::Colon))) return parse_label_or_case();
    const auto body_of_loop = [&] {
        ++loops_;
        ++breaks_;
        Statement* const s = parse_body();
        --loops_;
        --breaks_;
        return s;
    };
    const Warnings warn_of(unit_);
    switch (word()) {
    case Word::If: {
        next();
        auto* s = make<IfStatement>(t.at);
        numbered();
        s->test = parse_test();
        warn_of.of_condition(s->test, Warnings::Condition::If, function_);
        s->head_end = last_token();
        s->then = parse_body();
        const Position at_else = peek().at;
        if (accept(Word::Else)) {
            s->at_else = at_else;
            numbered();
            s->otherwise = parse_body();
        }
        return s;
    }
    case Word::While: {
        next();
        auto* s = make<WhileStatement>(t.at);
        numbered(3);
        s->test = parse_test();
        warn_of.of_condition(s->test, Warnings::Condition::Loop, function_);
        s->head_end = last_token();
        s->body = body_of_loop();
        return s;
    }
    case Word::Do: {
        next();
        auto* s = make<WhileStatement>(t.at, StatementKind::DoWhile);
        numbered(3);
        s->body = body_of_loop();
        if (!accept(Word::While)) syntax_error();
        s->test = parse_test(true);
        warn_of.of_condition(s->test, Warnings::Condition::EndOfLoop, function_);
        s->head_end = last_token();
        accept(Mark::Semicolon);        // (Microsoft C does without)
        return s;
    }
    case Word::For: {
        next();
        auto* s = make<ForStatement>(t.at);
        expect(Mark::LeftParenthesis);
        std::optional<InScope> own;     // (C of today: a variable declared here is the loop's)
        if (!unit_.target.is_cpp() && starts_type()) own.emplace(*this, new_scope(ScopeKind::Block));
        if (!accept(Mark::Semicolon)) {
            if (starts_type() && (cpp_ == nullptr || cpp_->is_declaration(*this))) {
                s->first = parse_declaration_statement();
            } else {
                auto* first = make<ExpressionStatement>(peek().at);
                first->expression = whole(parse_expression());
                warn_of.of_statement(first->expression, first->at, function_);
                s->first = first;
                expect(Mark::Semicolon);
            }
            s->first->end = last_token();
        }
        numbered(3);
        if (!at(Mark::Semicolon)) {
            s->test = whole(tested(parse_expression()));
            warn_of.of_condition(s->test, Warnings::Condition::Loop, function_);
            numbered(labels_of(s->test, false));
        }
        expect(Mark::Semicolon);
        if (!at(Mark::RightParenthesis)) {
            s->step = whole(parse_expression());
            warn_of.of_statement(s->step, s->step->at, function_);
        }
        expect(Mark::RightParenthesis);
        s->head_end = last_token();
        s->body = body_of_loop();
        return s;
    }
    case Word::Switch: {
        next();
        auto* s = make<SwitchStatement>(t.at);
        numbered(4);
        expect(Mark::LeftParenthesis);
        s->value = whole(expressions_.promoted(cpp_ != nullptr ? cpp_->switched(*this, parse_expression()) : parse_expression()));
        expect(Mark::RightParenthesis);
        s->head_end = last_token();
        if (!s->value->type->is_integer() && !s->value->type->is_error()) unit_.diagnostics.error(t.at, 2450, "switch expression of type '" + text_of(s->value->type) + "' is illegal");
        switches_.push_back(s);
        ++breaks_;
        s->body = parse_body();
        --breaks_;
        switches_.pop_back();
        if (unit_.target.is_cpp() && s->cases.size() == 1 && s->cases[0]->kind == StatementKind::Default) unit_.diagnostics.warning(s->body->end, 4065, 3, "switch statement contains 'default' but no 'case' labels");
        return s;
    }
    case Word::Break: case Word::Continue: {
        const bool is_break = at(Word::Break);
        next();
        if ((is_break ? breaks_ : loops_) == 0) unit_.diagnostics.error(t.at, is_break ? 2043 : 2044, is_break ? "illegal break" : "illegal continue");
        expect(Mark::Semicolon);
        return make<Statement>(t.at, is_break ? StatementKind::Break : StatementKind::Continue);
    }
    case Word::Goto: {
        next();
        auto* s = make<GotoStatement>(t.at);
        if (at_name()) {
            const Token name = take();
            LabelDeclaration*& label = labels_[name.text];
            if (label == nullptr) {
                label = make<LabelDeclaration>(name.at);
                label->name = name.text;
                numbered();
            }
            label->is_used = true;
            s->label = label;
        } else {
            syntax_error();
        }
        expect(Mark::Semicolon);
        return s;
    }
    case Word::Return: {
        next();
        auto* s = make<ReturnStatement>(t.at);
        const QualifiedType result = function_->function_type()->result;
        returns_.any = true;
        if (at(Mark::Semicolon)) {
            if (!result->is_void() && !result->is_error() && function_->special != SpecialMember::Constructor && function_->special != SpecialMember::Destructor) warn_of.of_empty_return(*function_, t.at);
        } else {
            returns_.with_value = true;
            Expression* const e = parse_expression();
            const bool gives_nothing = !unit_.target.is_cpp() && e->type->is_void();
            if (result->is_void() || gives_nothing) {
                if (!result->is_void()) {
                    unit_.diagnostics.warning(t.at, 4070, 1, "return of a 'void' expression");
                } else if (!e->type->is_error()) {
                    const std::string text = "'" + *function_->name + "' : 'void' function returning a value";
                    if (unit_.target.is_cpp()) unit_.diagnostics.error(t.at, 2562, text);
                    else unit_.diagnostics.warning(t.at, 4098, 1, text);
                }
                auto* alone = make<ExpressionStatement>(t.at);
                alone->expression = whole(e);
                auto* both = make<CompoundStatement>(t.at);
                both->scope = scope_;
                both->end = t.at;
                both->statements = {alone, s};
                expect(Mark::Semicolon);
                return both;
            }
            s->value = whole(converted(e, result, Expressions::For::Return));
        }
        expect(Mark::Semicolon);
        return s;
    }
    case Word::Asm: return parse_assembly();
    case Word::Try: case Word::Leave: return parse_structured_exception();
    default: break;
    }
    if (starts_type() && (cpp_ == nullptr || cpp_->is_declaration(*this))) return parse_declaration_statement();
    auto* s = make<ExpressionStatement>(t.at);
    s->expression = whole(parse_expression());
    warn_of.of_statement(s->expression, s->at, function_);
    const Expression* called = s->expression;
    while (const auto* c = as<CastExpression>(called)) called = c->operand;
    if (function_ != nullptr && as<CallExpression>(called) != nullptr && called->type->is_floating()) function_->drops_float = true;
    if (!expect(Mark::Semicolon)) skip_to_end_of_declaration();
    return s;
}

Statement* Parser::parse_structured_exception() {
    const Position position = peek().at;
    if (accept(Word::Leave)) {
        if (tries_ == 0) unit_.diagnostics.error(position, 2705, "illegal '__leave'");
        expect(Mark::Semicolon);
        return make<Statement>(position, StatementKind::Leave);
    }
    next();
    ++tries_;
    CompoundStatement* const body = parse_compound();
    --tries_;
    if (accept(Word::Except)) {
        auto* s = make<TryExceptStatement>(position);
        s->body = body;
        expect(Mark::LeftParenthesis);
        s->filter = whole(converted(parse_expression(), unit_.types.basic(TypeKind::Int), Expressions::For::Argument));
        expect(Mark::RightParenthesis);
        s->handler = parse_compound();
        return s;
    }
    if (accept(Word::Finally)) {
        auto* s = make<TryFinallyStatement>(position);
        s->body = body;
        s->handler = parse_compound();
        return s;
    }
    syntax_error();
    return body;
}

// (in _asm large and small letters are the same in a label)
LabelDeclaration* Parser::label_of_assembly(const Token& name) {
    if (const auto known = labels_.find(name.text); known != labels_.end()) return known->second;
    for (const auto& [text, label] : labels_)
        if (same_but_for_case(*text, *name.text)) return label;
    auto* label = make<LabelDeclaration>(name.at);
    label->name = name.text;
    labels_.emplace(name.text, label);
    numbered();
    return label;
}

// The member of the record `record` is or leads to; when it is none, of any record that has one of that name.
FieldDeclaration* Parser::member_of_assembly(const QualifiedType& record, const Token& name) {
    const Type* t = record.type;
    while (t != nullptr) {
        if (const auto* p = as<PointerType>(t)) t = p->to.type;
        else if (const auto* a = as<ArrayType>(t)) t = a->element.type;
        else break;
    }
    const auto member = [&](const ClassDeclaration* c) { return c != nullptr && c->members != nullptr ? as<FieldDeclaration>(c->members->find(name.text)) : nullptr; };
    if (const auto* c = as<ClassType>(t)) return member(c->declaration);
    FieldDeclaration* found = nullptr;
    for (const ClassDeclaration* c : records_) {
        FieldDeclaration* const f = member(c);
        if (f == nullptr) continue;
        if (found != nullptr && (found->offset != f->offset || found->type.type != f->type.type)) {
            unit_.diagnostics.error(name.at, 2410, "'" + *name.text + "' : ambiguous member name");
            break;
        }
        found = f;
    }
    return found;
}

AssemblyLine Parser::line_of_assembly(const std::string& text, Position at) {
    AssemblyLine out;
    out.at = at;
    out.text = text;
    // (a sum without operands takes one off the stack here, in 16 bits too, where _asm of Visual C++ 1.52c does not)
    if (is_sum_alone(text)) out.text += "p st(1), st";
    const auto is_of_name = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_' || c == '$' || c == '@'; };
    for (std::size_t i = 0, words = 0; i < text.size();) {
        if (!is_of_name(text[i])) {
            ++i;
            continue;
        }
        const std::size_t first = i;
        while (i < text.size() && is_of_name(text[i])) ++i;
        const std::string word = text.substr(first, i - first);
        // (the first word is the instruction)
        if (words++ == 0 || std::isdigit(static_cast<unsigned char>(word[0])) != 0 || is_register(word) || is_operator(word)) continue;
        if (Declaration* d = find(unit_.arena.name(word))) {
            d->is_used = true;
            out.uses.push_back({static_cast<std::uint32_t>(first), static_cast<std::uint32_t>(i), d});
        }
    }
    return out;
}

Statement* Parser::parse_assembly() {
    auto* out = make<AssemblyStatement>(peek().at);
    returns_.has_assembly = true;
    next();
    int braces = accept(Mark::LeftBrace) ? 1 : 0;
    const bool is_block = braces != 0;
    bool starts = true;
    std::vector<QualifiedType> records;         // what stands before each [ that is open
    QualifiedType record;                       // ... and before this word: a point and a member may follow
    while (!peek().is_end()) {
        const Token t = peek();
        if (is_block ? t.is(Mark::RightBrace) && braces == 1 : t.is(Mark::RightBrace) || (t.starts_line && !out->lines.empty())) break;
        if (!is_block && at(Word::Asm)) break;          // (the next statement)
        next();
        if (words_.of(t) == Word::Asm) {
            starts = true;
            continue;
        }
        if (t.is(Mark::LeftBrace)) ++braces;
        if (t.is(Mark::RightBrace)) --braces;
        if (starts || t.starts_line) {
            AssemblyLine& fresh = out->lines.emplace_back();
            fresh.at = t.at;
            starts = false;
            records.clear();
            record = {};
        }
        // A label, with an instruction behind it or not.
        if (t.kind == TokenKind::Name && out->lines.back().text.empty() && at(Mark::Colon)) {
            next();
            LabelDeclaration* const label = label_of_assembly(t);
            if (label->is_defined) unit_.diagnostics.error(t.at, 2045, "'" + *t.text + "' : label redefined");
            label->is_defined = label->is_used = true;
            if (out->lines.back().label != nullptr) out->lines.emplace_back().at = t.at;
            out->lines.back().label = label;
            continue;
        }
        AssemblyLine& line = out->lines.back();
        if (!line.text.empty() && t.space_before) line.text += ' ';
        const auto first = static_cast<std::uint32_t>(line.text.size());
        line.text += *t.text;
        const bool is_member = first != 0 && line.text[first - 1] == '.';
        if (t.is(Mark::LeftBracket)) records.push_back(std::exchange(record, {}));
        else if (t.is(Mark::RightBracket) && !records.empty()) {
            record = records.back();
            records.pop_back();
        } else if (!t.is(Mark::Dot) && t.kind != TokenKind::Name) record = {};
        // (the first word is the instruction, and so is what follows rep)
        if (first == 0 || t.kind != TokenKind::Name) continue;
        if (is_member) {
            if (FieldDeclaration* f = member_of_assembly(record, t)) {
                line.uses.push_back({first, static_cast<std::uint32_t>(line.text.size()), f});
                record = f->type;
            }
            continue;
        }
        if (words_.of(t) != Word::None || is_register(*t.text) || is_operator(*t.text) || are_prefixes(std::string_view(line.text).substr(0, first))) continue;
        Declaration* d = find(t.text);
        if (d == nullptr) d = label_of_assembly(t);
        const auto* of = as<ValueDeclaration>(d);
        const auto* name = as<TypedefDeclaration>(d);
        const auto* record_of = as<ClassDeclaration>(d);
        record = of != nullptr ? of->type : name != nullptr ? name->type : record_of != nullptr ? QualifiedType{record_of->type} : QualifiedType{};
        d->is_used = true;
        if (auto* v = as<VariableDeclaration>(d)) v->has_address_taken = true;
        line.uses.push_back({first, static_cast<std::uint32_t>(line.text.size()), d});
    }
    if (is_block) expect(Mark::RightBrace);
    accept(Mark::Semicolon);
    return out;
}

}  // namespace cb::build::front
