// core/http_posix.cpp -- http::get over BSD sockets and OpenSSL (see core/http.hpp; http_win.cpp is the same over WinHTTP).
// The request and the response are http_exchange.hpp's. TLS 1.2 or newer, the server's certificate checked against the system's store and its name against the
// host's. No proxy is used.
// cb-unity: alone (file-local helpers)
#ifndef _WIN32
#include "core/http.hpp"
#include "core/http_exchange.hpp"

#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <memory>
#include <string>

#include <openssl/err.h>
#include <openssl/ssl.h>

#include "openssl_posix.hpp"

namespace cb::http {

namespace {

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

}  // namespace

Bytes get(std::string_view url, const Options& options) {
    return get_over(
        [&options](std::string_view about, const Url& to, std::string_view request) {
            Connection c(about, to, options);
            c.write_all(request);
            return Received{c.read_all(), true};
        },
        url, options);
}

}  // namespace cb::http

#endif  // !_WIN32
