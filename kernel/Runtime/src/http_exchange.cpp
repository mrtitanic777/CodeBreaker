// cb-unity: alone (file-local helpers)
#include "core/http_exchange.hpp"

#include <algorithm>
#include <cstdlib>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "core/text.hpp"

namespace cb::http {

[[noreturn]] void fail(std::string_view url, int status, unsigned long os_code, const std::string& what) {
    throw HttpError(url, status, os_code, what + (os_code != 0 ? " (error " + std::to_string(os_code) + ")" : ""));
}

namespace {

std::optional<Url> parse(std::string_view url) {
    Url u;
    const std::size_t colon = url.find("://");
    if (colon == std::string_view::npos) return std::nullopt;
    const std::string scheme = text::lower(url.substr(0, colon));
    if (scheme != "http" && scheme != "https") return std::nullopt;
    u.secure = scheme == "https";
    std::string_view rest = url.substr(colon + 3);
    const std::size_t slash = rest.find_first_of("/?#");
    std::string_view authority = rest.substr(0, slash);
    rest = slash == std::string_view::npos ? std::string_view() : rest.substr(slash);
    if (const std::size_t at = authority.rfind('@'); at != std::string_view::npos) authority = authority.substr(at + 1);   // (no credentials are sent)
    if (authority.empty()) return std::nullopt;
    if (authority.front() == '[') {   // [IPv6]:port
        const std::size_t close = authority.find(']');
        if (close == std::string_view::npos) return std::nullopt;
        u.host = std::string(authority.substr(1, close - 1));
        if (close + 1 < authority.size() && authority[close + 1] == ':') u.port = std::string(authority.substr(close + 2));
    } else if (const std::size_t c = authority.rfind(':'); c != std::string_view::npos) {
        u.host = std::string(authority.substr(0, c));
        u.port = std::string(authority.substr(c + 1));
    } else {
        u.host = std::string(authority);
    }
    if (u.host.empty()) return std::nullopt;
    if (u.port.empty()) u.port = u.secure ? "443" : "80";
    if (!std::all_of(u.port.begin(), u.port.end(), [](char c) { return c >= '0' && c <= '9'; })) return std::nullopt;
    if (const std::size_t hash = rest.find('#'); hash != std::string_view::npos) rest = rest.substr(0, hash);
    u.target = rest.empty() || rest.front() != '/' ? "/" + std::string(rest) : std::string(rest);
    return u;
}

// A location header resolved against the URL it came from (absolute, scheme-relative, absolute-path or relative).
std::string resolve(const Url& base, std::string_view location) {
    if (is_http_url(location)) return std::string(location);
    const std::string origin = std::string(base.secure ? "https://" : "http://") + (base.host.find(':') != std::string::npos ? "[" + base.host + "]" : base.host) +
                               ((base.secure && base.port == "443") || (!base.secure && base.port == "80") ? "" : ":" + base.port);
    if (location.starts_with("//")) return std::string(base.secure ? "https:" : "http:") + std::string(location);
    if (location.starts_with("/")) return origin + std::string(location);
    std::string dir = base.target.substr(0, base.target.find('?'));
    dir = dir.substr(0, dir.rfind('/') + 1);
    return origin + dir + std::string(location);
}

struct Response {
    int status = 0;
    std::vector<std::pair<std::string, std::string>> headers;   // (names in lower case)
    std::string body;
    bool whole = true;

    std::optional<std::string> header(std::string_view name) const {
        for (const auto& [k, v] : headers)
            if (k == name) return v;
        return std::nullopt;
    }
};

std::string trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
    return std::string(s);
}

std::string dechunk(std::string_view url, std::string_view body) {
    std::string out;
    std::size_t at = 0;
    for (;;) {
        const std::size_t eol = body.find("\r\n", at);
        if (eol == std::string_view::npos) fail(url, 0, 0, "the response broke off (in a chunk's size)");
        std::string size_text(body.substr(at, eol - at));
        size_text = size_text.substr(0, size_text.find(';'));   // (chunk extensions)
        std::uint64_t size = 0;
        try {
            size = std::stoull(trim(size_text), nullptr, 16);
        } catch (...) {
            fail(url, 0, 0, "a chunk's size is not a number");
        }
        at = eol + 2;
        if (size == 0) return out;
        if (body.size() - at < 2 || size > body.size() - at - 2) fail(url, 0, 0, "the response broke off (in a chunk)");
        out.append(body.substr(at, static_cast<std::size_t>(size)));
        at += static_cast<std::size_t>(size) + 2;
    }
}

Response request(const Carrier& carry, std::string_view url, const Url& u, const Options& options) {
    const bool default_port = (u.secure && u.port == "443") || (!u.secure && u.port == "80");
    const std::string host = (u.host.find(':') != std::string::npos ? "[" + u.host + "]" : u.host) + (default_port ? "" : ":" + u.port);
    Received received = carry(url, u, "GET " + u.target + " HTTP/1.1\r\nHost: " + host + "\r\nUser-Agent: " + options.user_agent +
                (options.range.empty() ? "" : "\r\nRange: bytes=" + options.range) + "\r\nAccept: */*\r\nConnection: close\r\n\r\n");
    const std::string& raw = received.bytes;
    const std::size_t end = raw.find("\r\n\r\n");
    if (end == std::string::npos) fail(url, 0, 0, raw.empty() ? "no response" : "the response's header broke off");

    Response r;
    r.whole = received.whole;
    std::string_view head(raw.data(), end);
    const std::size_t first = head.find("\r\n");
    const std::string_view status_line = head.substr(0, first);
    if (!status_line.starts_with("HTTP/") || status_line.find(' ') == std::string_view::npos) fail(url, 0, 0, "no status");
    r.status = std::atoi(std::string(status_line.substr(status_line.find(' ') + 1, 3)).c_str());
    if (r.status < 100) fail(url, 0, 0, "no status");
    if (first != std::string_view::npos) {
        std::string_view rest = head.substr(first + 2);
        while (!rest.empty()) {
            const std::size_t eol = rest.find("\r\n");
            const std::string_view line = rest.substr(0, eol);
            if (const std::size_t colon = line.find(':'); colon != std::string_view::npos)
                r.headers.emplace_back(text::lower(trim(line.substr(0, colon))), trim(line.substr(colon + 1)));
            if (eol == std::string_view::npos) break;
            rest = rest.substr(eol + 2);
        }
    }
    const std::string_view body(raw.data() + end + 4, raw.size() - end - 4);
    const std::optional<std::string> encoding = r.header("transfer-encoding");
    r.body = encoding && text::lower(*encoding).find("chunked") != std::string::npos ? dechunk(url, body) : std::string(body);
    return r;
}

}  // namespace

Bytes get_over(const Carrier& carry, std::string_view url, const Options& options) {
    if (!is_http_url(url)) throw HttpError(url, 0, 0, "not an http or https URL");
    std::string current(url);
    for (int hop = 0;; ++hop) {
        const std::optional<Url> u = parse(current);
        if (!u) fail(url, 0, 0, "malformed URL");
        Response r = request(carry, url, *u, options);
        if (r.status >= 300 && r.status < 400 && r.status != 304) {
            const std::optional<std::string> location = r.header("location");
            if (!location || hop >= options.max_redirects) throw HttpError(url, r.status, 0, "HTTP status " + std::to_string(r.status));
            const std::string next = resolve(*u, *location);
            const std::optional<Url> n = parse(next);
            if (!n || (u->secure && !n->secure)) throw HttpError(url, r.status, 0, "HTTP status " + std::to_string(r.status));   // (as WinHTTP: never https to http)
            current = next;
            continue;
        }
        if (r.status >= 300) throw HttpError(url, r.status, 0, "HTTP status " + std::to_string(r.status));
        const std::optional<std::string> length = r.header("content-length");
        const bool chunked = r.header("transfer-encoding").has_value();   // (its last chunk says that it is the last)
        if (!length && !chunked && !r.whole) throw HttpError(url, r.status, 0, "the response broke off");
        if (length && !chunked) {
            const std::uint64_t expected = std::strtoull(length->c_str(), nullptr, 10);
            if (r.body.size() != expected)
                throw HttpError(url, r.status, 0, "the body is " + std::to_string(r.body.size()) + " bytes, not the " + std::to_string(expected) + " announced");
        }
        return Bytes(r.body.begin(), r.body.end());
    }
}

}  // namespace cb::http
