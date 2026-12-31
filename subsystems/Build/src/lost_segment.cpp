// build/lost_segment.cpp -- see lost_segment.hpp.
#include "build/lost_segment.hpp"

#include <algorithm>
#include <cstddef>
#include <set>
#include <string_view>
#include <vector>

#include "core/ascii.hpp"

namespace cb::build::lost_segment {

namespace {

constexpr std::size_t npos = static_cast<std::size_t>(-1);

struct Token {
    std::string_view text;
    std::size_t at = 0;
    std::size_t partner = npos;   // of a bracket
};

bool word_char(char c) { return text::is_word(c); }
bool is_word(std::string_view t) { return !t.empty() && word_char(t[0]) && !text::is_digit(t[0]); }

std::vector<Token> tokens_of(std::string_view s) {
    std::vector<Token> out;
    std::vector<std::size_t> open;
    for (std::size_t i = 0; i < s.size();) {
        const char c = s[i];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            ++i;
            continue;
        }
        if (s.substr(i).starts_with("//")) {
            i = std::min(s.find('\n', i), s.size());
            continue;
        }
        if (s.substr(i).starts_with("/*")) {
            const std::size_t end = s.find("*/", i + 2);
            i = end == npos ? s.size() : end + 2;
            continue;
        }
        std::size_t n = 1;
        if (c == '"' || c == '\'') {
            while (i + n < s.size() && s[i + n] != c) n += s[i + n] == '\\' ? 2 : 1;
            n = std::min(n + 1, s.size() - i);
        } else if (word_char(c)) {
            while (i + n < s.size() && word_char(s[i + n])) ++n;
        } else {
            for (const std::string_view two : {"->", "++", "--", "<<", ">>", "==", "!=", "<=", ">=", "&&", "||", "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^="})
                if (s.substr(i).starts_with(two)) n = 2;
        }
        Token t{s.substr(i, n), i, npos};
        if (c == '(' || c == '[' || c == '{') open.push_back(out.size());
        if ((c == ')' || c == ']' || c == '}') && !open.empty()) {
            t.partner = open.back();
            out[open.back()].partner = out.size();
            open.pop_back();
        }
        out.push_back(t);
        i += n;
    }
    return out;
}

bool one_of(std::string_view t, std::initializer_list<std::string_view> words) { return std::find(words.begin(), words.end(), t) != words.end(); }
bool says_far(std::string_view t) { return one_of(t, {"__far", "_far", "far", "FAR", "__huge", "_huge", "huge"}); }
// (LPSTR, LPVOID ...: the period's names of far pointers)
bool far_name(std::string_view t) { return (t.size() > 2 && t.starts_with("LP") && t[2] >= 'A' && t[2] <= 'Z' && t != "LPARAM") || one_of(t, {"FARPROC", "DLGPROC", "WNDPROC"}); }
bool word_name(std::string_view t) {
    return one_of(t, {"int", "int2", "uint2", "xunknown2", "undefined2", "short", "WORD", "UINT", "SHORT", "USHORT", "INT", "BOOL", "WPARAM", "size_t", "ATOM", "HANDLE", "HWND",
                      "HGLOBAL", "HLOCAL", "HINSTANCE"});
}
bool other_number(std::string_view t) {
    return one_of(t, {"long", "int4", "uint4", "xunknown4", "undefined4", "DWORD", "LONG", "ULONG", "LPARAM", "LRESULT", "float", "double", "char", "int1", "uint1", "xunknown1",
                      "undefined1", "BYTE", "CHAR", "bool"});
}

enum class Kind { FarPointer, NearPointer, Word, Other };

struct Cast {
    Kind kind = Kind::Other;
    std::size_t next = 0;        // the token after it
    bool to_far_pointer = false; // a near pointer to far pointers
};

struct Way {
    std::size_t next = 0;   // the token after what was read
    bool lost = false;      // a far pointer lies at its end, and 16 bits are left of it
};

class Function {
public:
    explicit Function(const std::string& c) : text_(c), t_(tokens_of(c)) {
        const auto first = std::find_if(t_.begin(), t_.end(), [](const Token& t) { return t.text == "{"; });
        body_ = static_cast<std::size_t>(first - t_.begin());
        declared();
    }

    std::optional<std::string> find() {
        for (std::size_t i = body_; i < t_.size(); ++i) {
            if (const auto c = cast(i); c && c->kind == Kind::FarPointer) {
                const Way w = value(c->next, false, 0);
                if (w.lost && !stored_as_word(i, w.next)) return written(i, w.next);
            } else if (t_[i].text == "=" && i > body_ + 1 && far_.contains(t_[i - 1].text) && plain_target(i - 1)) {
                const Way w = value(i + 1, false, 0);
                if (w.lost) return written(i - 1, w.next);
            }
        }
        return std::nullopt;
    }

private:
    std::string_view at(std::size_t i) const { return i < t_.size() ? t_[i].text : std::string_view(); }
    std::string written(std::size_t from, std::size_t to) const {
        const std::size_t end = to < t_.size() ? t_[to].at : text_.size();
        std::string s = text_.substr(t_[from].at, end - t_[from].at);
        while (!s.empty() && (s.back() == ' ' || s.back() == '\n' || s.back() == '\r')) s.pop_back();
        return s;
    }

    // the names of its variables and parameters that are far pointers, of those of 16 bits, and of the pointers to 16 bits
    void declared() {
        for (std::size_t i = 1; i + 1 < t_.size(); ++i) {
            if (!is_word(at(i)) || !one_of(at(i + 1), {";", ",", ")", "="})) continue;
            std::size_t k = i - 1;
            while (k > 0 && at(k) == "*") --k;
            const std::size_t stars = i - 1 - k;
            const std::string_view type = at(k);
            const std::string_view before = k > 0 ? at(k - 1) : ";";
            const bool starts = one_of(before, {";", "{", "}", ",", "(", ")"}) || one_of(before, {"struct", "const", "unsigned", "volatile"});
            if (stars == 1 && word_name(says_far(type) ? before : type)) to_words_.insert(at(i));
            if (stars == 1 && says_far(type)) far_.insert(at(i));
            else if (stars == 0 && starts && far_name(type)) far_.insert(at(i));
            else if (starts && is_word(type) && at(i + 1) != "=" && ((stars == 1 && !says_far(type)) || (stars == 0 && word_name(type)))) near_.insert(at(i));
        }
        for (const std::string_view n : far_) near_.erase(n);
    }

    std::optional<Cast> cast(std::size_t i) const {
        if (at(i) != "(" || t_[i].partner == npos || t_[i].partner == i + 1 || t_[i].partner - i > 9) return std::nullopt;
        const std::size_t end = t_[i].partner;
        std::size_t stars = 0;
        bool far = false;
        std::vector<std::string_view> words;
        for (std::size_t k = i + 1; k < end; ++k) {
            if (at(k) == "*") ++stars;
            else if (says_far(at(k))) far = true;
            else if (is_word(at(k)) && stars == 0) words.push_back(at(k));
            else return std::nullopt;
        }
        const std::string_view next = at(end + 1);
        if (words.empty() || next.empty() || !(word_char(next[0]) || one_of(next, {"(", "&", "*", "~", "!", "+", "-"}))) return std::nullopt;
        Cast c;
        c.next = end + 1;
        if (stars != 0) {
            c.kind = says_far(at(end - 2)) ? Kind::FarPointer : Kind::NearPointer;
            c.to_far_pointer = c.kind == Kind::NearPointer && far && stars == 2;
            return c;
        }
        const std::string_view name = words.back();
        const bool wide = std::find(words.begin(), words.end(), "long") != words.end();
        if (far_name(name)) c.kind = Kind::FarPointer;
        else if (!wide && (word_name(name) || name == "unsigned" || name == "signed")) c.kind = Kind::Word;
        else if (!other_number(name)) return std::nullopt;   // (a value in brackets)
        return c;
    }

    // one operand from token i on; `narrow`: 16 bits are taken of it
    Way value(std::size_t i, bool narrow, int depth) const {
        if (depth > 60 || i >= t_.size()) return {i + 1, false};
        if (const auto c = cast(i)) {
            const bool ends = c->kind == Kind::Other;   // (four bytes keep the segment, one byte is no place)
            const Way w = value(c->next, !ends && (narrow || c->kind != Kind::FarPointer), depth + 1);
            return {w.next, !ends && (w.lost || (c->kind == Kind::FarPointer && narrow))};
        }
        if (at(i) == "*" && narrow) {   // (a far pointer read out of a place that holds one)
            std::size_t j = i + 1;
            while (at(j) == "(" && !cast(j)) ++j;
            if (const auto c = cast(j); c && c->to_far_pointer) return {value(i + 1, false, depth + 1).next, true};
        }
        if (one_of(at(i), {"*", "-", "~", "!", "++", "--"})) return {value(i + 1, false, depth + 1).next, false};
        if (at(i) == "&") return operand(i + 1, narrow, depth + 1, true);
        return operand(i, narrow, depth + 1, false);
    }

    Way operand(std::size_t i, bool narrow, int depth, bool address) const {
        Way w{i + 1, false};
        const std::string_view first = at(i);
        const bool bracket = first == "(" && t_[i].partner != npos;
        if (bracket) {
            if (address && cast(i)) return value(i, narrow, depth);
            w = {t_[i].partner + 1, sum(i + 1, t_[i].partner, narrow, depth + 1)};
        } else if (is_word(first)) {
            if (at(i + 1) == "(" && t_[i + 1].partner != npos) {
                w = {t_[i + 1].partner + 1, first == "FP_OFF"};
            } else {
                std::string_view name = first;   // (or the last of codebreaker_frame.name)
                for (; at(w.next) == "."; w.next += 2) name = at(w.next + 1);
                w.lost = (narrow && far_.contains(name)) || (!address && near_.contains(name) && set_just_before(name, i, depth));
            }
        }
        bool through = false;
        for (;;) {
            const std::string_view next = at(w.next);
            if (next == "[" && t_[w.next].partner != npos) w.next = t_[w.next].partner + 1;
            else if (next == "->" || next == ".") w.next += 2;
            else if (next == "++" || next == "--") {
                ++w.next;
                continue;
            } else break;
            through = true;
        }
        if (through != address && !(address && bracket)) w.lost = false;   // (what is read through it, or the variable's own address)
        return w;
    }

    bool sum(std::size_t from, std::size_t to, bool narrow, int depth) const {
        bool lost = false;
        for (std::size_t i = from; i < to;) {
            const Way w = value(i, narrow, depth);
            lost = lost || w.lost;
            if (w.next >= to) return lost;
            if (!one_of(at(w.next), {"+", "-"})) return false;
            i = w.next + 1;
        }
        return lost;
    }

    // a 16-bit variable whose last value, with only plain statements since, is what is left of a far pointer
    bool set_just_before(std::string_view name, std::size_t use, int depth) const {
        for (std::size_t i = use; i-- > body_ + 2;) {
            if (one_of(at(i), {"{", "}", ":", "if", "while", "for", "do", "switch", "goto", "return"})) return false;
            if (at(i) != "=" || at(i - 1) != name || !one_of(at(i - 2), {";", "{", "}"})) continue;
            const Way w = value(i + 1, true, depth + 1);
            return w.lost && one_of(at(w.next), {";", "+", "-"}) && w.next < use;
        }
        return false;
    }

    // `name = ` where the pointer itself is set, not what it points to
    bool plain_target(std::size_t name) const {
        std::size_t first = name;
        while (first > 1 && at(first - 1) == "." && is_word(at(first - 2))) first -= 2;
        return one_of(at(first - 1), {";", "{", "}", ")", ":", ","}) && !(at(first - 1) == ")" && t_[first - 1].partner != npos && cast(t_[first - 1].partner));
    }

    // `*p = (T __far *)...;` with p a pointer to words: the offset is stored alone, and the segment by a statement of its own
    bool stored_as_word(std::size_t cast_at, std::size_t end) const {
        if (at(end) != ";" || cast_at < 4 || at(cast_at - 1) != "=" || at(cast_at - 3) != "*" || !one_of(at(cast_at - 4), {";", "{", "}"})) return false;
        return to_words_.contains(at(cast_at - 2));
    }

    const std::string& text_;
    std::vector<Token> t_;
    std::size_t body_ = 0;
    std::set<std::string_view> far_, near_, to_words_;
};

}  // namespace

std::optional<std::string> find(const std::string& c) {
    if (c.find("far") == std::string::npos && c.find("FAR") == std::string::npos && c.find("LP") == std::string::npos) return std::nullopt;
    return Function(c).find();
}

}  // namespace cb::build::lost_segment
