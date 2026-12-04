// core/http_posix.cpp -- http::get over BSD sockets and OpenSSL (see core/http.hpp; http_win.cpp is the same over WinHTTP).
// One request per connection (Connection: close): the body is what comes before the server closes, or the chunks of a
// chunked one. TLS 1.2 or newer, the server's certificate checked against the system's store and its name against the
// host's. Redirects are followed as WinHTTP follows them (not from https to http). No proxy is used.
// cb-unity: alone (file-local helpers)
#ifndef _WIN32
#include "core/http.hpp"

#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstring>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <openssl/err.h>
#include <openssl/ssl.h>

namespace cb::http {

namespace {

[[noreturn]] void fail(std::string_view url, int status, unsigned long os_code, const std::string& what) {
    throw HttpError(url, status, os_code, what + (os_code != 0 ? " (error " + std::to_string(os_code) + ")" : ""));
}

struct Url {
    bool secure = false;
    std::string host;
    std::string port;
    std::string target;   // the path and the query, "/" at least
};

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

std::optional<Url> parse(std::string_view url) {
    Url u;
    const std::size_t colon = url.find("://");
    if (colon == std::string_view::npos) return std::nullopt;
    const std::string scheme = lower(url.substr(0, colon));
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

struct Fd {
    int fd = -1;
    ~Fd() {
        if (fd >= 0) ::close(fd);
    }
};

struct SslFree {
    void operator()(SSL* s) const { SSL_free(s); }
    void operator()(SSL_CTX* c) const { SSL_CTX_free(c); }
};

// The process's TLS context: TLS 1.2 or newer, the system's certificate store. Made once; SSL_CTX is safe to share.
SSL_CTX* tls_context() {
    static const std::unique_ptr<SSL_CTX, SslFree> ctx = [] {
        std::unique_ptr<SSL_CTX, SslFree> c(SSL_CTX_new(TLS_client_method()));
        if (c) {
            SSL_CTX_set_min_proto_version(c.get(), TLS1_2_VERSION);
            SSL_CTX_set_default_verify_paths(c.get());
            SSL_CTX_set_verify(c.get(), SSL_VERIFY_PEER, nullptr);
        }
        return c;
    }();
    return ctx.get();
}

// A connected socket to host:port within the timeout (each address in turn), or the error.
int connect_to(std::string_view url, const Url& u, int timeout_ms) {
    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* found = nullptr;
    if (const int e = ::getaddrinfo(u.host.c_str(), u.port.c_str(), &hints, &found); e != 0)
        fail(url, 0, 0, "cannot resolve " + u.host + ": " + ::gai_strerror(e));
    std::unique_ptr<addrinfo, decltype(&::freeaddrinfo)> list(found, &::freeaddrinfo);
    int last = 0;
    for (addrinfo* a = found; a != nullptr; a = a->ai_next) {
        const int fd = ::socket(a->ai_family, a->ai_socktype | SOCK_CLOEXEC, a->ai_protocol);
        if (fd < 0) {
            last = errno;
            continue;
        }
        const int flags = ::fcntl(fd, F_GETFL, 0);
        ::fcntl(fd, F_SETFL, flags | O_NONBLOCK);
        int r = ::connect(fd, a->ai_addr, a->ai_addrlen);
        if (r != 0 && errno == EINPROGRESS) {
            pollfd p{fd, POLLOUT, 0};
            r = ::poll(&p, 1, timeout_ms);
            if (r == 1) {
                int err = 0;
                socklen_t len = sizeof(err);
                ::getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len);
                r = err == 0 ? 0 : (errno = err, -1);
            } else {
                if (r == 0) errno = ETIMEDOUT;   // (poll gave up: the time limit; else poll's own error)
                r = -1;
            }
        }
        if (r == 0) {
            ::fcntl(fd, F_SETFL, flags);   // blocking again, with a time limit on every send and receive
            return fd;
        }
        last = errno;
        ::close(fd);
    }
    fail(url, 0, static_cast<unsigned long>(last), "cannot connect to " + u.host + ":" + u.port + (last != 0 ? std::string(": ") + std::strerror(last) : ""));
}

void set_timeouts(int fd, int connect_ms, int receive_ms) {
    timeval send{connect_ms / 1000, (connect_ms % 1000) * 1000};
    timeval receive{receive_ms / 1000, (receive_ms % 1000) * 1000};
    ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &send, sizeof(send));
    ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &receive, sizeof(receive));
}

std::string tls_error() {
    const unsigned long e = ERR_get_error();
    if (e == 0) return std::string();
    char text[256];
    ERR_error_string_n(e, text, sizeof(text));
    return text;
}

// One connection: the request written, the whole response read (the server closes it after).
class Connection {
public:
    Connection(std::string_view url, const Url& u, const Options& options) : url_(url) {
        socket_.fd = connect_to(url, u, options.connect_timeout_ms);
        set_timeouts(socket_.fd, options.connect_timeout_ms, options.receive_timeout_ms);
        if (!u.secure) return;
        if (tls_context() == nullptr) fail(url, 0, 0, "TLS could not start: " + tls_error());
        ssl_.reset(SSL_new(tls_context()));
        if (!ssl_) fail(url, 0, 0, "TLS could not start: " + tls_error());
        SSL_set_fd(ssl_.get(), socket_.fd);
        SSL_set_tlsext_host_name(ssl_.get(), u.host.c_str());   // (the server's name, for servers with many)
        SSL_set1_host(ssl_.get(), u.host.c_str());              // (and the certificate must be for it)
        ERR_clear_error();
        if (SSL_connect(ssl_.get()) != 1) {
            const long verify = SSL_get_verify_result(ssl_.get());
            fail(url, 0, 0, verify != X509_V_OK ? std::string("the server's certificate is not trusted: ") + X509_verify_cert_error_string(verify)
                                                : "the TLS handshake failed: " + tls_error());
        }
    }

    void write_all(std::string_view data) {
        while (!data.empty()) {
            const long n = ssl_ ? SSL_write(ssl_.get(), data.data(), static_cast<int>(std::min<std::size_t>(data.size(), 1 << 20)))
                                : ::send(socket_.fd, data.data(), data.size(), MSG_NOSIGNAL);
            if (n <= 0) fail(url_, 0, static_cast<unsigned long>(errno), "request failed");
            data.remove_prefix(static_cast<std::size_t>(n));
        }
    }

    // Everything until the server closes the connection.
    std::string read_all() {
        std::string out;
        char buffer[65536];
        for (;;) {
            long n;
            if (ssl_) {
                n = SSL_read(ssl_.get(), buffer, sizeof(buffer));
                if (n <= 0) {
                    const int e = SSL_get_error(ssl_.get(), static_cast<int>(n));
                    if (e == SSL_ERROR_ZERO_RETURN) break;
                    if (e == SSL_ERROR_SYSCALL && errno == 0) break;   // (closed without close_notify: the length check below catches a cut)
                    fail(url_, 0, static_cast<unsigned long>(errno), errno == EAGAIN || errno == EWOULDBLOCK ? "the response timed out" : "the response broke off");
                }
            } else {
                n = ::recv(socket_.fd, buffer, sizeof(buffer), 0);
                if (n == 0) break;
                if (n < 0) {
                    if (errno == EINTR) continue;
                    fail(url_, 0, static_cast<unsigned long>(errno), errno == EAGAIN || errno == EWOULDBLOCK ? "the response timed out" : "the response broke off");
                }
            }
            out.append(buffer, static_cast<std::size_t>(n));
        }
        return out;
    }

private:
    std::string url_;
    Fd socket_;
    std::unique_ptr<SSL, SslFree> ssl_;
};

struct Response {
    int status = 0;
    std::vector<std::pair<std::string, std::string>> headers;   // (names in lower case)
    std::string body;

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
        std::size_t size = 0;
        try {
            size = std::stoull(trim(size_text), nullptr, 16);
        } catch (...) {
            fail(url, 0, 0, "a chunk's size is not a number");
        }
        at = eol + 2;
        if (size == 0) return out;
        if (body.size() < at + size + 2) fail(url, 0, 0, "the response broke off (in a chunk)");
        out.append(body.substr(at, size));
        at += size + 2;
    }
}

Response request(std::string_view url, const Url& u, const Options& options) {
    Connection c(url, u, options);
    const bool default_port = (u.secure && u.port == "443") || (!u.secure && u.port == "80");
    const std::string host = (u.host.find(':') != std::string::npos ? "[" + u.host + "]" : u.host) + (default_port ? "" : ":" + u.port);
    c.write_all("GET " + u.target + " HTTP/1.1\r\nHost: " + host + "\r\nUser-Agent: " + options.user_agent +
                "\r\nAccept: */*\r\nConnection: close\r\n\r\n");
    const std::string raw = c.read_all();
    const std::size_t end = raw.find("\r\n\r\n");
    if (end == std::string::npos) fail(url, 0, 0, raw.empty() ? "no response" : "the response's header broke off");

    Response r;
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
                r.headers.emplace_back(lower(trim(line.substr(0, colon))), trim(line.substr(colon + 1)));
            if (eol == std::string_view::npos) break;
            rest = rest.substr(eol + 2);
        }
    }
    const std::string_view body(raw.data() + end + 4, raw.size() - end - 4);
    const std::optional<std::string> encoding = r.header("transfer-encoding");
    r.body = encoding && lower(*encoding).find("chunked") != std::string::npos ? dechunk(url, body) : std::string(body);
    return r;
}

}  // namespace

Bytes get(std::string_view url, const Options& options) {
    if (!is_http_url(url)) throw HttpError(url, 0, 0, "not an http or https URL");
    std::string current(url);
    for (int hop = 0;; ++hop) {
        const std::optional<Url> u = parse(current);
        if (!u) fail(url, 0, 0, "malformed URL");
        Response r = request(url, *u, options);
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
        if (const std::optional<std::string> length = r.header("content-length"); length && !r.header("transfer-encoding")) {
            const std::uint64_t expected = std::strtoull(length->c_str(), nullptr, 10);
            if (r.body.size() != expected)
                throw HttpError(url, r.status, 0, "the body is " + std::to_string(r.body.size()) + " bytes, not the " + std::to_string(expected) + " announced");
        }
        return Bytes(r.body.begin(), r.body.end());
    }
}

}  // namespace cb::http

#endif  // !_WIN32
