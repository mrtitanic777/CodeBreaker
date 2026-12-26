#include "core/json.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <format>
#include <unordered_map>
#include <utility>
#include <vector>

#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/text.hpp"

namespace cb::json {

namespace {

// Position (1-based line and column) of the 1-based byte index nlohmann reports.
std::pair<std::uint32_t, std::uint32_t> line_column(std::string_view text, std::size_t byte) {
    std::uint32_t line = 1, col = 1;
    const std::size_t stop = byte == 0 ? 0 : std::min(byte - 1, text.size());
    for (std::size_t i = 0; i < stop; ++i) {
        if (text[i] == '\n') {
            ++line;
            col = 1;
        } else {
            ++col;
        }
    }
    return {line, col};
}

[[noreturn]] void fail(std::string_view name, std::string_view text, const nlohmann::json::parse_error& e) {
    const auto [line, col] = line_column(text, e.byte);
    // e.what() carries nlohmann's own "[json.exception.parse_error.101] parse error at line 1, column 3: ..." text;
    // keep the part after the location, which says what was wrong.
    std::string what = e.what();
    if (const auto at = what.find("]: "); at == std::string::npos) what = "invalid JSON";
    else what = what.substr(at + 3);
    throw ParseError(name, line, col, what);
}

// Reads a well-formed document into the Json nlohmann's parser gives for it, several times as fast: an object's members are gathered first and moved into
// an object of the right size, where nlohmann's ordered_map copies every member it holds (with all that is under it) each time it grows. What is not
// well formed, or is unusual (nesting past kDepth, a number no double holds), it leaves: read() is then false, and nlohmann's parser reads the text or
// says what is wrong with it.
class QuickReader {
public:
    explicit QuickReader(std::string_view text, std::span<const std::string_view> without = {})
        : at_(text.data()), end_(text.data() + text.size()), without_(without) {}

    bool read(Json& out) {
        if (!value(out, 0)) return false;
        space();
        return at_ == end_;
    }

private:
    static constexpr int kDepth = 500;
    static constexpr std::size_t kSmall = 16;   // members up to which a repeated key is looked for one by one

    void space() {
        while (at_ != end_ && (*at_ == ' ' || *at_ == '\n' || *at_ == '\r' || *at_ == '\t')) ++at_;
    }
    bool take(char c) {
        space();
        if (at_ == end_ || *at_ != c) return false;
        ++at_;
        return true;
    }
    bool word(std::string_view w) {
        if (static_cast<std::size_t>(end_ - at_) < w.size() || std::string_view(at_, w.size()) != w) return false;
        at_ += w.size();
        return true;
    }

    bool value(Json& out, int depth) {
        space();
        if (at_ == end_ || depth > kDepth) return false;
        switch (*at_) {
            case '{': ++at_; return object(out, depth);
            case '[': ++at_; return array(out, depth);
            case '"': {
                out = Json(Json::value_t::string);
                ++at_;
                return string(out.get_ref<Json::string_t&>());
            }
            case 't': out = true; return word("true");
            case 'f': out = false; return word("false");
            case 'n': out = nullptr; return word("null");
            default: return number(out);
        }
    }

    bool object(Json& out, int depth) {
        const std::size_t base = members_.size();
        std::unordered_map<std::string, std::size_t> places;   // key -> member, once there are more than kSmall
        if (!take('}')) {
            do {
                std::string key;
                if (!take('"') || !string(key) || !take(':')) return false;
                Json v;
                if (!value(v, depth + 1)) return false;
                if (std::ranges::find(without_, key) != without_.end()) continue;
                // a key given again: its last value, in its first place
                std::size_t k = members_.size();
                if (k - base <= kSmall) {
                    k = base;
                    while (k < members_.size() && members_[k].first != key) ++k;
                } else {
                    if (places.empty())
                        for (std::size_t i = base; i < members_.size(); ++i) places.emplace(members_[i].first, i);
                    k = places.emplace(key, k).first->second;
                }
                if (k < members_.size()) members_[k].second = std::move(v);
                else members_.emplace_back(std::move(key), std::move(v));
            } while (take(','));
            if (!take('}')) return false;
        }
        out = Json(Json::value_t::object);
        auto& to = out.get_ref<Json::object_t&>();
        to.reserve(members_.size() - base);
        for (std::size_t i = base; i < members_.size(); ++i) to.emplace_back(std::move(members_[i].first), std::move(members_[i].second));
        members_.erase(members_.begin() + static_cast<std::ptrdiff_t>(base), members_.end());
        return true;
    }

    bool array(Json& out, int depth) {
        const std::size_t base = items_.size();
        if (!take(']')) {
            do {
                Json v;
                if (!value(v, depth + 1)) return false;
                items_.push_back(std::move(v));
            } while (take(','));
            if (!take(']')) return false;
        }
        out = Json(Json::value_t::array);
        auto& to = out.get_ref<Json::array_t&>();
        to.reserve(items_.size() - base);
        for (std::size_t i = base; i < items_.size(); ++i) to.push_back(std::move(items_[i]));
        items_.erase(items_.begin() + static_cast<std::ptrdiff_t>(base), items_.end());
        return true;
    }

    // A string's text, from after its opening quote to after its closing one.
    bool string(std::string& out) {
        bool ascii = true;
        while (true) {
            const char* from = at_;
            while (at_ != end_ && *at_ != '"' && *at_ != '\\' && static_cast<unsigned char>(*at_) >= 0x20) {
                if (static_cast<unsigned char>(*at_) >= 0x80) ascii = false;
                ++at_;
            }
            if (at_ == end_ || static_cast<unsigned char>(*at_) < 0x20) return false;
            out.append(from, at_);
            if (*at_++ == '"') return ascii || text::is_valid_utf8(out);
            if (at_ == end_) return false;
            switch (*at_++) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'u': {
                    std::uint32_t cp = 0;
                    if (!hex4(cp)) return false;
                    if (cp >= 0xD800 && cp < 0xDC00) {
                        std::uint32_t low = 0;
                        if (!word("\\u") || !hex4(low) || low < 0xDC00 || low > 0xDFFF) return false;
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
                    } else if (cp >= 0xDC00 && cp < 0xE000) {
                        return false;
                    }
                    text::append_utf8(out, cp);
                    break;
                }
                default: return false;
            }
        }
    }
    bool hex4(std::uint32_t& out) {
        if (end_ - at_ < 4) return false;
        const auto [stop, error] = std::from_chars(at_, at_ + 4, out, 16);
        if (error != std::errc() || stop != at_ + 4) return false;
        at_ += 4;
        return true;
    }

    // -?(0|[1-9][0-9]*)(.[0-9]+)?([eE][+-]?[0-9]+)?
    bool number(Json& out) {
        const char* from = at_;
        const auto digits = [this] {
            const char* first = at_;
            while (at_ != end_ && *at_ >= '0' && *at_ <= '9') ++at_;
            return at_ != first;
        };
        const bool negative = at_ != end_ && *at_ == '-';
        if (negative) ++at_;
        if (at_ != end_ && *at_ == '0') ++at_;
        else if (!digits()) return false;
        bool whole = true;
        if (at_ != end_ && *at_ == '.') {
            whole = false;
            ++at_;
            if (!digits()) return false;
        }
        if (at_ != end_ && (*at_ == 'e' || *at_ == 'E')) {
            whole = false;
            ++at_;
            if (at_ != end_ && (*at_ == '+' || *at_ == '-')) ++at_;
            if (!digits()) return false;
        }
        if (whole && negative) {
            std::int64_t v = 0;
            if (std::from_chars(from, at_, v).ec == std::errc()) return out = v, true;
        } else if (whole) {
            std::uint64_t v = 0;
            if (std::from_chars(from, at_, v).ec == std::errc()) return out = v, true;
        }
        double v = 0;   // (a whole number past 64 bits too)
        if (std::from_chars(from, at_, v).ec != std::errc() || !std::isfinite(v)) return false;
        return out = v, true;
    }

    const char* at_;
    const char* end_;
    std::span<const std::string_view> without_;           // the members left out
    std::vector<std::pair<std::string, Json>> members_;   // of the objects being read, the innermost's last
    std::vector<Json> items_;                             // of the arrays being read, likewise
};

Json parse_named(std::string_view name, std::string_view text, std::span<const std::string_view> without = {}) {
    if (Json quick; QuickReader(text, without).read(quick)) return quick;
    try {
        const Json::parser_callback_t keep = [without](int, Json::parse_event_t event, Json& at) {
            return event != Json::parse_event_t::key || std::ranges::find(without, at.get_ref<const std::string&>()) == without.end();
        };
        return Json::parse(text.begin(), text.end(), without.empty() ? nullptr : keep, true, false);
    } catch (const nlohmann::json::parse_error& e) {
        fail(name, text, e);
    }
}

// ---- the wide layout (", " and ": " separators, non-ASCII escaped) -------------------------------------------------------------

void wide_string(std::string& out, const std::string& s) {
    out.push_back('"');
    auto u_escape = [&out](char32_t u) { out += std::format("\\u{:04x}", static_cast<unsigned>(u)); };
    const std::string clean = text::is_valid_utf8(s) ? std::string() : text::sanitize_utf8(s);
    const std::string& t = clean.empty() ? s : clean;
    for (std::size_t i = 0; i < t.size();) {
        const auto b = static_cast<unsigned char>(t[i]);
        if (b < 0x80) {
            switch (b) {
                case '"': out += "\\\""; break;
                case '\\': out += "\\\\"; break;
                case '\n': out += "\\n"; break;
                case '\r': out += "\\r"; break;
                case '\t': out += "\\t"; break;
                case '\b': out += "\\b"; break;
                case '\f': out += "\\f"; break;
                default:
                    if (b < 0x20) u_escape(b);
                    else out.push_back(static_cast<char>(b));
            }
            ++i;
            continue;
        }
        const std::size_t len = b >= 0xF0 ? 4 : b >= 0xE0 ? 3 : 2;
        char32_t cp = b & (0xFFu >> (len + 1));
        for (std::size_t k = 1; k < len; ++k) cp = (cp << 6) | (static_cast<unsigned char>(t[i + k]) & 0x3Fu);
        i += len;
        if (cp >= 0x10000) {
            cp -= 0x10000;
            u_escape(0xD800 + (cp >> 10));
            u_escape(0xDC00 + (cp & 0x3FF));
        } else {
            u_escape(cp);
        }
    }
    out.push_back('"');
}

void wide_value(std::string& out, const Json& j, int indent, int depth) {
    auto newline = [&](int d) {
        out.push_back('\n');
        out.append(static_cast<std::size_t>(indent * d), ' ');
    };
    switch (j.type()) {
        case nlohmann::json::value_t::null: out += "null"; break;
        case nlohmann::json::value_t::boolean: out += j.get<bool>() ? "true" : "false"; break;
        case nlohmann::json::value_t::number_integer: out += std::to_string(j.get<std::int64_t>()); break;
        case nlohmann::json::value_t::number_unsigned: out += std::to_string(j.get<std::uint64_t>()); break;
        case nlohmann::json::value_t::number_float: {
            std::string f = text::format_double(j.get<double>());
            if (f.find_first_of(".en") == std::string::npos) f += ".0";   // a whole number keeps one decimal: "1.0"
            out += f;
            break;
        }
        case nlohmann::json::value_t::string: wide_string(out, j.get<std::string>()); break;
        case nlohmann::json::value_t::array: {
            if (j.empty()) { out += "[]"; break; }
            out.push_back('[');
            bool first = true;
            for (const auto& item : j) {
                if (!first) out += indent > 0 ? "," : ", ";
                first = false;
                if (indent > 0) newline(depth + 1);
                wide_value(out, item, indent, depth + 1);
            }
            if (indent > 0) newline(depth);
            out.push_back(']');
            break;
        }
        case nlohmann::json::value_t::object: {
            if (j.empty()) { out += "{}"; break; }
            out.push_back('{');
            bool first = true;
            for (const auto& [key, value] : j.items()) {
                if (!first) out += indent > 0 ? "," : ", ";
                first = false;
                if (indent > 0) newline(depth + 1);
                wide_string(out, key);
                out += ": ";
                wide_value(out, value, indent, depth + 1);
            }
            if (indent > 0) newline(depth);
            out.push_back('}');
            break;
        }
        default: out += "null"; break;   // binary and discarded values have no JSON form
    }
}

}  // namespace

Json parse(std::string_view text) { return parse_named("<json>", text); }

Json parse_without(std::string_view text, std::span<const std::string_view> members) { return parse_named("<json>", text, members); }

Json load(const std::filesystem::path& p) {
    const std::string content = fs::read_text(p);
    std::string_view body = content;
    if (body.starts_with("\xEF\xBB\xBF")) body.remove_prefix(3);   // a UTF-8 BOM is not part of the document
    return parse_named(fs::to_text(p), body);
}

bool try_parse(std::string_view text, Json& out) {
    Json value = Json::parse(text.begin(), text.end(), nullptr, false, false);
    if (value.is_discarded()) return false;
    out = std::move(value);
    return true;
}

std::string dump(const Json& j, Style style) {
    switch (style) {
        case Style::Compact: return j.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
        case Style::Pretty: return j.dump(2, ' ', false, nlohmann::json::error_handler_t::replace);
        case Style::PythonCompatible:
        case Style::PythonCompatiblePretty: {
            std::string out;
            wide_value(out, j, style == Style::PythonCompatiblePretty ? 2 : 0, 0);
            return out;
        }
    }
    return {};
}

void save(const std::filesystem::path& p, const Json& j, Style style) {
    const std::string text = dump(j, style) + "\n";
    fs::write_file_atomic(p, as_bytes(text));
}

}  // namespace cb::json
