// cb-unity: alone (file-local helpers)
// core/http_own.cpp -- http::get over a socket and CodeBreaker's own TLS (see core/http_exchange.hpp).
#ifdef _WIN32
#include <chrono>
#include <cstdlib>
#include <optional>
#include <string>

#include "core/http_exchange.hpp"
#include "core/socket.hpp"
#include "core/tls.hpp"

namespace cb::http::own {

namespace {

Received carry(std::string_view url, const Url& to, std::string_view request, const Options& options) {
    const std::chrono::milliseconds connect_time(options.connect_timeout_ms), receive_time(options.receive_timeout_ms);
    std::string why;
    std::optional<net::Socket> socket = net::connect_to_host(to.host, static_cast<std::uint16_t>(std::atoi(to.port.c_str())), connect_time, &why);
    if (!socket) fail(url, 0, 0, why);
    socket->set_send_timeout(connect_time);
    socket->set_receive_timeout(receive_time);
    Received got;
    if (to.secure) {
        try {
            tls::Client tls(*socket, to.host);
            tls.send(as_bytes(request));
            for (Bytes part = tls.receive(); !part.empty(); part = tls.receive()) got.bytes.append(as_text(part));
            got.whole = tls.ended_properly();
        } catch (const tls::TlsError& e) {
            fail(url, 0, 0, e.what());
        }
        return got;
    }
    if (!socket->send(request)) fail(url, 0, 0, "request failed");
    Bytes part(65536);
    for (;;) {
        const std::int64_t n = socket->receive(part);
        if (n < 0) fail(url, 0, 0, socket->timed_out() ? "the response timed out" : "the response broke off");
        if (n == 0) return got;
        got.bytes.append(as_text(ByteView(part).first(static_cast<std::size_t>(n))));
    }
}

}  // namespace

Bytes get(std::string_view url, const Options& options) {
    return get_over([&options](std::string_view about, const Url& to, std::string_view request) { return carry(about, to, request, options); }, url, options);
}

}  // namespace cb::http::own

#endif  // _WIN32
