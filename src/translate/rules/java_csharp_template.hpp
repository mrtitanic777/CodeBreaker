// translate/rules/java_csharp_template.hpp -- the reader of the C# templates of the API-mapping registry: an expression with holes, read into L2.
//
// The holes are the call's own target and arguments (`{t}`, `{0}` ...); the rest is a small C# expression (a type's static call or member, `new`, a
// literal, an operator) that Pass::fill in java_csharp_expressions.cpp makes into nodes.
#pragma once

#include "translate/rules/java_csharp_pass.hpp"

namespace cb::translate::rules::java_csharp {

namespace jcs {

class TemplateReader {
public:
    TemplateReader(Make& make, std::string_view text, HoleFn hole, TypeP result) : mk_(make), s_(text), hole_(std::move(hole)), result_(std::move(result)) {}

    // The whole template as one expression (its type the call's); a template that is not one is a Declined.
    Node* read() {
        Node* e = assignment();
        skip();
        if (at_ < s_.size()) fail();
        if (!e->type || std::holds_alternative<ir::AnyType>(e->type->body)) e->type = result_;
        return e;
    }

private:
    [[noreturn]] void fail() const { throw Declined{"library", "a C# template the rule set does not read: " + std::string(s_)}; }
    void skip() {
        while (at_ < s_.size() && s_[at_] == ' ') ++at_;
    }
    bool eat(std::string_view tok) {
        skip();
        if (s_.substr(at_).starts_with(tok)) {
            at_ += tok.size();
            return true;
        }
        return false;
    }
    bool peek(std::string_view tok) {
        skip();
        return s_.substr(at_).starts_with(tok);
    }
    std::string ident() {
        skip();
        const std::size_t start = at_;
        while (at_ < s_.size() && (std::isalnum(static_cast<unsigned char>(s_[at_])) != 0 || s_[at_] == '_')) ++at_;
        if (start == at_) fail();
        return std::string(s_.substr(start, at_ - start));
    }
    static std::optional<TypeP> keyword_type(std::string_view w) {
        if (w == "int") return ir::i32_type();
        if (w == "uint") return ir::prim_type(ir::Prim::U32);
        if (w == "long") return ir::prim_type(ir::Prim::I64);
        if (w == "double") return ir::prim_type(ir::Prim::F64);
        if (w == "float") return ir::prim_type(ir::Prim::F32);
        if (w == "char") return char_type();
        if (w == "bool") return ir::bool_type();
        if (w == "string") return ir::class_type("System.String");
        if (w == "object") return ir::class_type("System.Object");
        return std::nullopt;
    }

    Node* assignment() {
        Node* left = binary(0);
        if (peek("==")) return left;
        if (eat("=")) {
            Node* right = assignment();
            return mk_.assign(left, right);
        }
        return left;
    }
    Node* binary(int level) {
        static const std::vector<std::vector<std::string_view>> levels = {{"||"}, {"&&"}, {"==", "!="}, {"+", "-"}, {"*", "/", "%"}};
        if (level >= static_cast<int>(levels.size())) return unary();
        Node* left = binary(level + 1);
        for (;;) {
            bool matched = false;
            for (std::string_view op : levels[static_cast<std::size_t>(level)]) {
                if (peek(op) && !(op == "=" )) {
                    eat(op);
                    Node* right = binary(level + 1);
                    const TypeP type = level <= 2 ? ir::bool_type() : left->type;
                    left = ir::make(mk_.arena(), ir::Binary{.op = std::string(op), .left = left, .right = right}, type);
                    matched = true;
                    break;
                }
            }
            if (!matched) return left;
        }
    }
    Node* unary() {
        if (eat("!")) return ir::make(mk_.arena(), ir::Unary{.op = "!", .x = unary()}, ir::bool_type());
        if (peek("(")) {   // a cast `(T)x`, or a parenthesised expression
            const std::size_t save = at_;
            eat("(");
            skip();
            const std::size_t start = at_;
            while (at_ < s_.size() && (std::isalnum(static_cast<unsigned char>(s_[at_])) != 0 || s_[at_] == '.' || s_[at_] == '_')) ++at_;
            const std::string word(s_.substr(start, at_ - start));
            if (!word.empty() && eat(")")) {
                skip();
                const bool operand_follows = at_ < s_.size() && (s_[at_] == '{' || s_[at_] == '(' || std::isalnum(static_cast<unsigned char>(s_[at_])) != 0);
                if (operand_follows) {
                    const std::optional<TypeP> kw = keyword_type(word);
                    return mk_.cast(kw ? *kw : ir::class_type(dotnet_class(word)), unary());
                }
            }
            at_ = save;
        }
        return postfix(primary());
    }
    std::vector<Node*> arguments() {
        std::vector<Node*> out;
        if (eat(")")) return out;
        for (;;) {
            skip();
            if (s_.substr(at_).starts_with("{*}")) {
                at_ += 3;
                for (Node* n : hole_("*")) out.push_back(n);
            } else {
                out.push_back(assignment());
            }
            if (eat(")")) return out;
            if (!eat(",")) fail();
        }
    }
    Node* postfix(Node* e) {
        for (;;) {
            if (eat(".")) {
                const std::string name = ident();
                if (eat("(")) e = mk_.call(e, name, arguments(), TypeP{});
                else e = mk_.field(e, name, TypeP{});
            } else if (eat("[")) {
                Node* index = assignment();
                if (!eat("]")) fail();
                e = ir::make(mk_.arena(), ir::Index{.arr = e, .index = index}, TypeP{});
            } else if (eat("(")) {   // a delegate called
                auto* call = ir::get<ir::Call>(e = ir::make(mk_.arena(), ir::Call{.target = e, .sym = mk_.method("Invoke"), .args = arguments()}, TypeP{}));
                call->sym->flags.push_back("delegate");
            } else {
                return e;
            }
        }
    }
    Node* primary() {
        skip();
        if (at_ >= s_.size()) fail();
        const char c = s_[at_];
        if (c == '{') {
            const std::size_t close = s_.find('}', at_);
            if (close == std::string_view::npos) fail();
            const std::string key(s_.substr(at_ + 1, close - at_ - 1));
            at_ = close + 1;
            std::vector<Node*> got = hole_(key);
            if (got.size() != 1) fail();
            return got[0];
        }
        if (c == '"') {
            const std::size_t close = s_.find('"', at_ + 1);
            if (close == std::string_view::npos) fail();
            Node* lit = mk_.text(std::string(s_.substr(at_ + 1, close - at_ - 1)));
            at_ = close + 1;
            return lit;
        }
        if (std::isdigit(static_cast<unsigned char>(c)) != 0) {
            const std::size_t start = at_;
            while (at_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[at_])) != 0) ++at_;
            return mk_.number(std::stoll(std::string(s_.substr(start, at_ - start))));
        }
        if (eat("(")) {
            Node* inner = assignment();
            if (!eat(")")) fail();
            return inner;
        }
        const std::string word = ident();
        if (word == "new") {
            const std::string type_word = ident();
            const std::optional<TypeP> kw = keyword_type(type_word);
            const TypeP made = kw ? *kw : ir::class_type(dotnet_class(type_word));
            if (!eat("(")) fail();
            return ir::make(mk_.arena(), ir::New{.sym = ir::make_sym(ir::SymKind::Ctor, type_word), .args = arguments()}, made);
        }
        // a type, then its members: `Math.Abs(...)`, `System.Threading.Thread.Sleep(...)`, `char.IsDigit(...)`, `StringComparison.Ordinal`
        std::vector<std::string> chain{word};
        for (;;) {
            const std::size_t save = at_;
            if (!eat(".")) break;
            chain.push_back(ident());
            if (peek("(")) break;
            (void)save;
        }
        if (chain.size() < 2) fail();
        const std::string member = chain.back();
        chain.pop_back();
        const std::string cls = text::join(chain, ".");
        const std::optional<TypeP> kw = chain.size() == 1 ? keyword_type(cls) : std::nullopt;
        const TypeP owner = kw ? *kw : ir::class_type(chain.size() == 1 ? dotnet_class(cls) : cls);
        Node* type = mk_.type_name(owner);
        if (eat("(")) {
            auto sym = mk_.method(member, qual(owner) != nullptr ? std::optional<std::string>(*qual(owner)) : std::nullopt, true);
            return ir::make(mk_.arena(), ir::Call{.target = type, .sym = sym, .args = arguments()}, TypeP{});
        }
        return ir::make(mk_.arena(), ir::Select{.obj = type, .sym = ir::make_sym(ir::SymKind::Field, member, std::nullopt, true)}, TypeP{});
    }

    Make& mk_;
    std::string_view s_;
    HoleFn hole_;
    TypeP result_;
    std::size_t at_ = 0;
};

}  // namespace jcs

}  // namespace cb::translate::rules::java_csharp
