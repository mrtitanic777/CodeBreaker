// JsonValue, its parser and its writer. Numbers are integers: nothing CodeBreaker writes in JSON is fractional.
#include "Json.hpp"

#include <cctype>
#include <cstdio>

namespace RuleCheck {

JsonValue JsonValue::MakeBoolean(bool value) {
    JsonValue result;
    result.kind_ = Kind::Boolean;
    result.boolean_ = value;
    return result;
}

JsonValue JsonValue::MakeNumber(std::int64_t value) {
    JsonValue result;
    result.kind_ = Kind::Number;
    result.integer_ = value;
    return result;
}

JsonValue JsonValue::MakeString(std::string value) {
    JsonValue result;
    result.kind_ = Kind::String;
    result.text_ = std::move(value);
    return result;
}

JsonValue JsonValue::MakeArray() {
    JsonValue result;
    result.kind_ = Kind::Array;
    return result;
}

JsonValue JsonValue::MakeObject() {
    JsonValue result;
    result.kind_ = Kind::Object;
    return result;
}

const JsonValue* JsonValue::Find(std::string_view name) const {
    if (kind_ != Kind::Object) {
        return nullptr;
    }
    for (std::size_t i = 0; i < names_.size(); ++i) {
        if (names_[i] == name) {
            return &elements_[i];
        }
    }
    return nullptr;
}

void JsonValue::Append(JsonValue value) {
    elements_.push_back(std::move(value));
}

void JsonValue::Set(std::string name, JsonValue value) {
    for (std::size_t i = 0; i < names_.size(); ++i) {
        if (names_[i] == name) {
            elements_[i] = std::move(value);
            return;
        }
    }
    names_.push_back(std::move(name));
    elements_.push_back(std::move(value));
}

namespace {

class JsonParser {
public:
    explicit JsonParser(std::string_view text) : text_(text) {}

    std::optional<JsonValue> ParseDocument(std::string& error) {
        std::optional<JsonValue> value = ParseValue();
        SkipSpace();
        if (value && position_ != text_.size()) {
            Fail("text after the value");
            value.reset();
        }
        if (!value) {
            error = error_;
        }
        return value;
    }

private:
    std::optional<JsonValue> ParseValue() {
        SkipSpace();
        if (position_ >= text_.size()) {
            return Fail("unexpected end");
        }
        char next = text_[position_];
        if (next == '{') {
            return ParseObject();
        }
        if (next == '[') {
            return ParseArray();
        }
        if (next == '"') {
            std::optional<std::string> text = ParseString();
            return text ? std::optional<JsonValue>(JsonValue::MakeString(*text)) : std::nullopt;
        }
        if (next == '-' || std::isdigit(static_cast<unsigned char>(next))) {
            return ParseNumber();
        }
        return ParseWord();
    }

    std::optional<JsonValue> ParseObject() {
        JsonValue object = JsonValue::MakeObject();
        ++position_;
        SkipSpace();
        if (Accept('}')) {
            return object;
        }
        do {
            SkipSpace();
            std::optional<std::string> name = ParseString();
            SkipSpace();
            if (!name || !Accept(':')) {
                return Fail("expected a member name and ':'");
            }
            std::optional<JsonValue> value = ParseValue();
            if (!value) {
                return std::nullopt;
            }
            object.Set(std::move(*name), std::move(*value));
            SkipSpace();
        } while (Accept(','));
        return Accept('}') ? std::optional<JsonValue>(std::move(object)) : Fail("expected ',' or '}'");
    }

    std::optional<JsonValue> ParseArray() {
        JsonValue array = JsonValue::MakeArray();
        ++position_;
        SkipSpace();
        if (Accept(']')) {
            return array;
        }
        do {
            std::optional<JsonValue> value = ParseValue();
            if (!value) {
                return std::nullopt;
            }
            array.Append(std::move(*value));
            SkipSpace();
        } while (Accept(','));
        return Accept(']') ? std::optional<JsonValue>(std::move(array)) : Fail("expected ',' or ']'");
    }

    std::optional<std::string> ParseString() {
        if (!Accept('"')) {
            Fail("expected a string");
            return std::nullopt;
        }
        std::string result;
        while (position_ < text_.size() && text_[position_] != '"') {
            char next = text_[position_++];
            if (next != '\\') {
                result += next;
                continue;
            }
            if (position_ >= text_.size() || !AppendEscape(result)) {
                Fail("bad escape");
                return std::nullopt;
            }
        }
        if (!Accept('"')) {
            Fail("unterminated string");
            return std::nullopt;
        }
        return result;
    }

    bool AppendEscape(std::string& result) {
        char escape = text_[position_++];
        switch (escape) {
        case '"': result += '"'; return true;
        case '\\': result += '\\'; return true;
        case '/': result += '/'; return true;
        case 'b': result += '\b'; return true;
        case 'f': result += '\f'; return true;
        case 'n': result += '\n'; return true;
        case 'r': result += '\r'; return true;
        case 't': result += '\t'; return true;
        case 'u': return AppendUnicodeEscape(result);
        default: return false;
        }
    }

    // \uXXXX, written as UTF-8 (surrogate pairs are not needed by anything CodeBreaker writes).
    bool AppendUnicodeEscape(std::string& result) {
        if (position_ + 4 > text_.size()) {
            return false;
        }
        unsigned code = 0;
        for (int i = 0; i < 4; ++i) {
            char digit = text_[position_++];
            if (!std::isxdigit(static_cast<unsigned char>(digit))) {
                return false;
            }
            code = code * 16 + static_cast<unsigned>(std::isdigit(static_cast<unsigned char>(digit))
                                                         ? digit - '0'
                                                         : (std::tolower(digit) - 'a' + 10));
        }
        if (code < 0x80) {
            result += static_cast<char>(code);
        } else if (code < 0x800) {
            result += static_cast<char>(0xC0 | (code >> 6));
            result += static_cast<char>(0x80 | (code & 0x3F));
        } else {
            result += static_cast<char>(0xE0 | (code >> 12));
            result += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
            result += static_cast<char>(0x80 | (code & 0x3F));
        }
        return true;
    }

    std::optional<JsonValue> ParseNumber() {
        bool negative = Accept('-');
        std::int64_t value = 0;
        std::size_t start = position_;
        while (position_ < text_.size() && std::isdigit(static_cast<unsigned char>(text_[position_]))) {
            value = value * 10 + (text_[position_++] - '0');
        }
        if (position_ == start) {
            return Fail("expected digits");
        }
        if (position_ < text_.size() && (text_[position_] == '.' || text_[position_] == 'e' || text_[position_] == 'E')) {
            return Fail("only whole numbers are supported");
        }
        return JsonValue::MakeNumber(negative ? -value : value);
    }

    std::optional<JsonValue> ParseWord() {
        if (text_.substr(position_, 4) == "true") {
            position_ += 4;
            return JsonValue::MakeBoolean(true);
        }
        if (text_.substr(position_, 5) == "false") {
            position_ += 5;
            return JsonValue::MakeBoolean(false);
        }
        if (text_.substr(position_, 4) == "null") {
            position_ += 4;
            return JsonValue();
        }
        return Fail("unexpected character");
    }

    void SkipSpace() {
        while (position_ < text_.size() && std::isspace(static_cast<unsigned char>(text_[position_]))) {
            ++position_;
        }
    }

    bool Accept(char expected) {
        if (position_ < text_.size() && text_[position_] == expected) {
            ++position_;
            return true;
        }
        return false;
    }

    std::nullopt_t Fail(const char* what) {
        if (error_.empty()) {
            std::size_t line = 1;
            for (std::size_t i = 0; i < position_ && i < text_.size(); ++i) {
                line += text_[i] == '\n' ? 1 : 0;
            }
            error_ = std::string(what) + " at line " + std::to_string(line);
        }
        return std::nullopt;
    }

    std::string_view text_;
    std::size_t position_ = 0;
    std::string error_;
};

void WriteQuoted(const std::string& text, std::string& out) {
    out += '"';
    for (char c : text) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (static_cast<unsigned char>(c) < 0x20) {
                char escape[8];
                std::snprintf(escape, sizeof escape, "\\u%04x", static_cast<unsigned>(c));
                out += escape;
            } else {
                out += c;
            }
        }
    }
    out += '"';
}

void WriteValue(const JsonValue& value, int depth, std::string& out) {
    const std::string indent(static_cast<std::size_t>(depth + 1) * 2, ' ');
    const std::string closing(static_cast<std::size_t>(depth) * 2, ' ');
    switch (value.GetKind()) {
    case JsonValue::Kind::Null: out += "null"; return;
    case JsonValue::Kind::Boolean: out += value.AsBoolean() ? "true" : "false"; return;
    case JsonValue::Kind::Number: out += std::to_string(value.AsInteger()); return;
    case JsonValue::Kind::String: WriteQuoted(value.AsString(), out); return;
    case JsonValue::Kind::Array:
    case JsonValue::Kind::Object: break;
    }
    const bool isObject = value.IsObject();
    const auto& elements = value.Elements();
    if (elements.empty()) {
        out += isObject ? "{}" : "[]";
        return;
    }
    out += isObject ? "{\n" : "[\n";
    for (std::size_t i = 0; i < elements.size(); ++i) {
        out += indent;
        if (isObject) {
            WriteQuoted(value.MemberNames()[i], out);
            out += ": ";
        }
        WriteValue(elements[i], depth + 1, out);
        out += i + 1 < elements.size() ? ",\n" : "\n";
    }
    out += closing;
    out += isObject ? '}' : ']';
}

}  // namespace

std::optional<JsonValue> ParseJson(std::string_view text, std::string& error) {
    return JsonParser(text).ParseDocument(error);
}

std::string WriteJson(const JsonValue& value) {
    std::string out;
    WriteValue(value, 0, out);
    out += '\n';
    return out;
}

}  // namespace RuleCheck
