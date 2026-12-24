// JsonValue: the JSON that component.json and index.json are written in. Parsing keeps an object's members in
// file order, and writing is deterministic, so the generated index never changes unless the code did.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace RuleCheck {

class JsonValue {
public:
    enum class Kind { Null, Boolean, Number, String, Array, Object };

    JsonValue() = default;
    static JsonValue MakeBoolean(bool value);
    static JsonValue MakeNumber(std::int64_t value);
    static JsonValue MakeString(std::string value);
    static JsonValue MakeArray();
    static JsonValue MakeObject();

    Kind GetKind() const { return kind_; }
    bool IsString() const { return kind_ == Kind::String; }
    bool IsNumber() const { return kind_ == Kind::Number; }
    bool IsArray() const { return kind_ == Kind::Array; }
    bool IsObject() const { return kind_ == Kind::Object; }

    bool AsBoolean() const { return boolean_; }
    std::int64_t AsInteger() const { return integer_; }
    const std::string& AsString() const { return text_; }

    // Array elements, or an object's member values (in the order of MemberNames()).
    const std::vector<JsonValue>& Elements() const { return elements_; }
    const std::vector<std::string>& MemberNames() const { return names_; }

    // The member called `name`, or null when this is not an object or has no such member.
    const JsonValue* Find(std::string_view name) const;

    void Append(JsonValue value);
    void Set(std::string name, JsonValue value);

private:
    Kind kind_ = Kind::Null;
    bool boolean_ = false;
    std::int64_t integer_ = 0;
    std::string text_;
    std::vector<std::string> names_;
    std::vector<JsonValue> elements_;
};

// Parses `text`; on failure returns nothing and sets `error` to what went wrong and where.
std::optional<JsonValue> ParseJson(std::string_view text, std::string& error);

// Writes `value` indented by two spaces, one member or element per line, ending with a newline.
std::string WriteJson(const JsonValue& value);

}  // namespace RuleCheck
