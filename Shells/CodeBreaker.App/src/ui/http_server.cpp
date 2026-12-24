#include "ui/http_server.hpp"

#include <algorithm>
#include <cstdint>
#include <optional>

#include "core/socket.hpp"
#include "core/text.hpp"

namespace cb::ui::http {

const std::string& Request::header(std::string_view name) const {
    static const std::string none;
    const auto it = headers.find(name);
    return it == headers.end() ? none : it->second;
}

namespace {
// The next word of `s` from `at` (words are separated by spaces or tabs); empty at the end.
std::string_view next_word(std::string_view s, std::size_t& at) {
    while (at < s.size() && (s[at] == ' ' || s[at] == '\t')) ++at;
    const std::size_t from = at;
    while (at < s.size() && s[at] != ' ' && s[at] != '\t') ++at;
    return s.substr(from, at - from);
}
}  // namespace

bool parse_head(std::string_view head, Request& req) {
    std::size_t line_end = head.find('\n');
    std::string_view first = head.substr(0, line_end);
    if (!first.empty() && first.back() == '\r') first.remove_suffix(1);
    std::size_t at = 0;
    req.method = std::string(next_word(first, at));
    req.path = std::string(next_word(first, at));
    if (req.method.empty() || req.path.empty()) return false;
    while (line_end != std::string_view::npos) {
        const std::size_t from = line_end + 1;
        line_end = head.find('\n', from);
        std::string_view line = head.substr(from, line_end == std::string_view::npos ? std::string_view::npos : line_end - from);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        const std::size_t colon = line.find(':');
        if (colon == std::string_view::npos) continue;
        req.headers.insert_or_assign(text::lower(line.substr(0, colon)), std::string(text::trim(line.substr(colon + 1))));
    }
    return true;
}

Reader::Reader(net::Socket& socket, std::function<bool()> keep_waiting) : socket_(socket), keep_waiting_(std::move(keep_waiting)) {}

bool Reader::more() {
    char chunk[8192];
    for (;;) {
        const auto n = socket_.receive(ByteSpan(reinterpret_cast<std::uint8_t*>(chunk), sizeof chunk));
        if (n > 0) {
            buffer_.append(chunk, static_cast<std::size_t>(n));
            return true;
        }
        if (n == 0 || !socket_.timed_out() || !keep_waiting_ || !keep_waiting_()) return false;
    }
}

int Reader::read_head(Request& req) {
    std::size_t end;
    while ((end = buffer_.find("\r\n\r\n")) == std::string::npos) {
        if (buffer_.size() > kMaxHead) return 431;   // a head that never ends
        if (!more()) return -1;
    }
    if (end > kMaxHead) return 431;
    head_end_ = end;
    req = Request{};
    if (!parse_head(std::string_view(buffer_).substr(0, end), req)) return 400;
    return 0;
}

int Reader::read_body(Request& req) {
    std::size_t want = 0;
    if (const auto it = req.headers.find("content-length"); it != req.headers.end()) {
        const std::optional<std::uint64_t> n = text::parse_int<std::uint64_t>(it->second);
        if (!n) return 400;
        if (*n > kMaxBody) return 413;   // (before a byte of the body is kept)
        want = static_cast<std::size_t>(*n);
    }
    const std::size_t start = head_end_ + 4;
    while (buffer_.size() < start + want)
        if (!more()) return -1;
    req.body = buffer_.substr(start, want);
    buffer_.erase(0, start + want);
    return 0;
}

const char* reason(int status) {
    switch (status) {
        case 200: return "OK";
        case 202: return "Accepted";
        case 400: return "Bad Request";
        case 401: return "Unauthorized";
        case 403: return "Forbidden";
        case 404: return "Not Found";
        case 405: return "Method Not Allowed";
        case 406: return "Not Acceptable";
        case 413: return "Content Too Large";
        case 421: return "Misdirected Request";
        case 431: return "Request Header Fields Too Large";
        case 500: return "Internal Server Error";
        case 503: return "Service Unavailable";
        default: return "OK";
    }
}

bool same_text(std::string_view a, std::string_view b) {
    unsigned diff = a.size() == b.size() ? 0u : 1u;
    for (std::size_t i = 0; i < std::min(a.size(), b.size()); ++i) diff |= static_cast<unsigned char>(a[i] ^ b[i]);
    return diff == 0;
}

}  // namespace cb::ui::http
