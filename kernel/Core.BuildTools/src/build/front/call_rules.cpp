#include "build/front/call_rules.hpp"

#include <algorithm>
#include <array>
#include <cctype>

#include "build/front/literals.hpp"
#include "build/front/parser.hpp"

namespace cb::build::front {

std::optional<RegisterSet> RegisterSet::named(std::string_view name, bool is_16) {
    while (name.starts_with('_')) name.remove_prefix(1);
    std::string word(name);
    std::ranges::transform(word, word.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    static constexpr std::array<std::string_view, 12> kWords{"ax", "cx", "dx", "bx", "sp", "bp", "si", "di", "es", "cs", "ss", "ds"};
    static constexpr std::string_view kBytes = "acdb";
    if (!is_16) {
        if (word.size() != 3 || word[0] != 'e') return std::nullopt;
        const auto known = std::find(kWords.begin(), kWords.begin() + 8, std::string_view(word).substr(1));
        return known == kWords.begin() + 8 ? std::nullopt : std::optional(whole(static_cast<int>(known - kWords.begin())));
    }
    if (const auto known = std::ranges::find(kWords, std::string_view(word)); known != kWords.end()) return whole(static_cast<int>(known - kWords.begin()));
    if (word.size() != 2 || (word[1] != 'l' && word[1] != 'h')) return std::nullopt;
    const std::size_t r = kBytes.find(word[0]);
    if (r == std::string_view::npos) return std::nullopt;
    return word[1] == 'l' ? lower_byte(static_cast<int>(r)) : upper_byte(static_cast<int>(r));
}

std::optional<RegisterPlaces> place_in_registers(RegisterSet set, int size, bool is_pointer, RegisterSet& used) {
    using R = RegisterSet;
    std::vector<RegisterPlaces> choices;
    if (size == 1) {
        for (const int r : {R::kAX, R::kDX, R::kBX, R::kCX})
            for (const bool upper : {false, true}) choices.push_back({{r}, upper});
    } else if (size == 2) {
        for (const int r : {R::kAX, R::kDX, R::kBX, R::kCX, R::kSI, R::kDI, R::kES, R::kDS}) choices.push_back({{r}, false});
    } else if (size == 4) {
        constexpr std::array<std::array<int, 2>, 15> kPairs{{      // the high one first
            {R::kDX, R::kAX}, {R::kCX, R::kBX}, {R::kCX, R::kAX}, {R::kCX, R::kSI}, {R::kDX, R::kBX}, {R::kDI, R::kAX}, {R::kCX, R::kDI}, {R::kDX, R::kSI},
            {R::kDI, R::kBX}, {R::kSI, R::kAX}, {R::kCX, R::kDX}, {R::kDX, R::kDI}, {R::kDI, R::kSI}, {R::kSI, R::kBX}, {R::kBX, R::kAX}}};
        for (const auto& [high, low] : kPairs) choices.push_back({{low, high}, false});
        if (is_pointer)
            for (const int segment : {R::kDS, R::kES})
                for (const int r : {R::kCX, R::kDX, R::kDI, R::kSI, R::kBX, R::kAX}) choices.push_back({{r, segment}, false});
    } else if (size == 8) {
        choices.push_back({{R::kDX, R::kCX, R::kBX, R::kAX}, false});
    }
    for (RegisterPlaces& c : choices) {
        RegisterSet wanted;
        for (const int r : c.words) wanted.add(size != 1 ? R::whole(r) : c.upper_half ? R::upper_byte(r) : R::lower_byte(r));
        if (wanted.touches(used) || !set.has(wanted)) continue;
        used.add(wanted);
        return std::move(c);
    }
    return std::nullopt;
}

RegisterSet CallRules::all_changes() const {
    RegisterSet all;
    if (changes) all = *changes;
    else
        for (const int r : {RegisterSet::kAX, RegisterSet::kCX, RegisterSet::kDX, RegisterSet::kBX, RegisterSet::kES}) all.add(RegisterSet::whole(r));
    if (changes_exactly) return all;
    if (arguments)
        for (const RegisterSet& r : *arguments) all.add(r);
    if (result) all.add(*result);
    return all;
}

std::optional<PlainRules> as_plain(const CallRules& rules) {
    using R = RegisterSet;
    const RegisterSet eax = R::whole(R::kAX), ecx = R::whole(R::kCX), edx = R::whole(R::kDX);
    if (rules.has_code) return std::nullopt;
    PlainRules out;
    out.callee_pops = rules.callee_pops;
    if (rules.arguments) {
        if (rules.arguments->size() > 2) return std::nullopt;
        for (const RegisterSet& r : *rules.arguments)
            if (!(r == (out.in_registers++ == 0 ? ecx : edx))) return std::nullopt;
    }
    if (rules.result && !(*rules.result == eax)) return std::nullopt;
    if (rules.changes) {
        RegisterSet usual = eax;
        usual.add(ecx);
        usual.add(edx);
        if (!(*rules.changes == usual)) return std::nullopt;
    }
    return out;
}

// #pragma aux [(like)] name ["pattern"] [= code] [parm ...] [value ...] [modify ...]
void Parser::parse_call_rules(const Pragma& p) {
    std::size_t i = 1;
    std::size_t end = p.tokens.size();
    const auto more = [&] { return i < end; };
    const auto is = [&](Mark m) { return more() && p.tokens[i].is(m); };
    bool is_wrong = false;
    const auto refuse = [&] {
        if (!is_wrong) unit_.diagnostics.error(p.at, 1001, "#pragma aux : not understood: '" + (more() ? *p.tokens[i].text : std::string("end")) + "'");
        is_wrong = true;
    };
    const auto name = [&]() -> Name {
        if (more() && p.tokens[i].kind == TokenKind::Name) return p.tokens[i++].text;
        refuse();
        return nullptr;
    };
    // `__modify` is `modify`
    const auto word = [&] {
        std::string_view w = more() && p.tokens[i].kind == TokenKind::Name ? std::string_view(*p.tokens[i].text) : std::string_view();
        while (w.starts_with('_')) w.remove_prefix(1);
        return w;
    };
    const auto accept_word = [&](std::string_view wanted) { return word() == wanted ? (++i, true) : false; };
    const auto set = [&] {
        RegisterSet out;
        for (++i; more() && !is(Mark::RightBracket); ++i) {
            const auto r = p.tokens[i].kind == TokenKind::Name ? RegisterSet::named(*p.tokens[i].text, unit_.target.is_16()) : std::nullopt;
            if (!r) {
                refuse();
                break;
            }
            out.add(*r);
        }
        if (!is(Mark::RightBracket)) refuse();
        ++i;
        return out;
    };
    const auto known = [&](Name of) -> const CallRules* {
        if (const auto* t = as<TypedefDeclaration>(find(of)))
            if (const auto* f = as<FunctionType>(t->type.type)) return f->rules;
        const auto at = unit_.call_rules.find(of);
        return at == unit_.call_rules.end() ? nullptr : at->second;
    };

    Name like = nullptr;
    if (is(Mark::LeftParenthesis)) {
        ++i;
        like = name();
        if (!is(Mark::RightParenthesis)) refuse();
        ++i;
    }
    const Name of = name();
    if (is_wrong) return;
    CallRules rules;
    if (const CallRules* before = known(like != nullptr ? like : of)) rules = *before;
    else if (like != nullptr) unit_.diagnostics.error(p.at, 1001, "#pragma aux : '" + *like + "' has no rules");
    if (more() && p.tokens[i].kind == TokenKind::Text) rules.name_pattern = read_characters(unit_, *p.tokens[i++].text, p.at).bytes;
    while (rules.name_pattern.ends_with('\0')) rules.name_pattern.pop_back();
    if (is(Mark::Assign)) {
        rules.has_code = true;
        rules.bytes.clear();
        rules.lines.clear();
        for (++i; more() && (p.tokens[i].kind == TokenKind::Text || p.tokens[i].kind == TokenKind::Number); ++i) {
            const Token& t = p.tokens[i];
            if (t.kind == TokenKind::Number) {
                rules.bytes.push_back(static_cast<std::uint8_t>(read_number(unit_, *t.text, p.at).integer));
            } else {
                std::string text = read_characters(unit_, *t.text, p.at).bytes;
                while (text.ends_with('\0')) text.pop_back();
                rules.lines.push_back(line_of_assembly(text, p.at));
            }
        }
        // (their order would be lost)
        if (!rules.bytes.empty() && !rules.lines.empty()) return refuse();
    }
    if (!p.tokens.empty() && p.tokens.back().is(Mark::Semicolon)) --end;
    while (more() && !is_wrong) {
        if (accept_word("parm")) {
            for (;;) {
                if (accept_word("caller")) rules.callee_pops = false;
                else if (accept_word("routine")) rules.callee_pops = true;
                else break;
            }
            rules.arguments.emplace();
            while (is(Mark::LeftBracket) && !is_wrong) rules.arguments->push_back(set());
        } else if (accept_word("value")) {
            if (!is(Mark::LeftBracket)) return refuse();
            // (a floating result is on the 8087's stack in any case)
            if (i + 2 < end && p.tokens[i + 1].kind == TokenKind::Number && *p.tokens[i + 1].text == "8087" && p.tokens[i + 2].is(Mark::RightBracket)) i += 3;
            else rules.result = set();
        } else if (accept_word("modify")) {
            rules.changes_exactly = accept_word("exact");
            if (!is(Mark::LeftBracket)) return refuse();
            rules.changes = set();
        } else {
            refuse();
        }
    }
    if (is_wrong) return;
    const CallRules* const made = unit_.arena.make<CallRules>(std::move(rules));
    if (auto* t = as<TypedefDeclaration>(find(of))) {
        const auto* f = as<FunctionType>(t->type.type);
        if (f == nullptr) return unit_.diagnostics.error(p.at, 1001, "#pragma aux : '" + *of + "' is no function");
        FunctionType changed = *f;
        changed.rules = made;
        t->type.type = unit_.types.function(changed);
        return;
    }
    unit_.call_rules[of] = made;
}

bool is_convention_unknown(const CallExpression& call, const FunctionType& type) {
    const auto* const named = as<ReferenceExpression>(call.function);
    return !type.has_prototype && !call.arguments.empty() && (named == nullptr || as<FunctionDeclaration>(named->declaration) == nullptr);
}

}  // namespace cb::build::front
