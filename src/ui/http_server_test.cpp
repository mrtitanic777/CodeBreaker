#include "ui/http_server.hpp"

#include <string>
#include <thread>

#include "core/socket.hpp"
#include "core/testing.hpp"

using namespace cb;
namespace http = cb::ui::http;
using std::chrono::milliseconds;

namespace {
// What a server's Reader makes of `sent`, written by a client that then closes: each request's head status, the body
// status where the head was read, and the method, path and body of each request read whole.
std::string served(const std::string& sent) {
    auto listener = net::Listener::listen("127.0.0.1", 0);
    if (!listener) return "no listener";
    const std::uint16_t port = listener->port();
    std::thread client([port, sent] {
        if (auto s = net::connect("127.0.0.1", port)) s->send(sent);
    });
    std::string out;
    if (auto c = listener->accept(milliseconds(5000))) {
        http::Reader in(*c);
        for (;;) {
            http::Request req;
            const int head = in.read_head(req);
            out += std::to_string(head);
            if (head != 0) break;
            const int body = in.read_body(req);
            out += "/" + std::to_string(body);
            if (body != 0) break;
            out += " " + req.method + " " + req.path + " [" + req.body + "] ";
        }
    }
    client.join();
    return out;
}
}  // namespace

CB_TEST("ui.http.a_head_gives_the_method_the_path_and_lower_case_headers", [] {
    http::Request req;
    CB_CHECK(http::parse_head("POST /call HTTP/1.1\r\nHost: 127.0.0.1:80\r\nX-CodeBreaker-Token:  abc \r\nnot a header\r\n", req));
    CB_CHECK_EQ(req.method, std::string("POST"));
    CB_CHECK_EQ(req.path, std::string("/call"));
    CB_CHECK_EQ(req.header("host"), std::string("127.0.0.1:80"));
    CB_CHECK_EQ(req.header("x-codebreaker-token"), std::string("abc"));
    CB_CHECK_EQ(req.header("content-length"), std::string(""));
    http::Request bad;
    CB_CHECK(!http::parse_head("GARBAGE\r\n", bad));
    CB_CHECK(!http::parse_head("", bad));
});

CB_TEST("ui.http.a_connection_reads_request_after_request", [] {
    CB_CHECK_EQ(served("GET /ping HTTP/1.1\r\nHost: x\r\n\r\nPOST /call HTTP/1.1\r\nContent-Length: 5\r\n\r\nhello"),
                std::string("0/0 GET /ping [] 0/0 POST /call [hello] -1"));
});

CB_TEST("ui.http.a_request_too_large_or_malformed_is_refused_with_its_status", [] {
    CB_CHECK_EQ(served("POST /call HTTP/1.1\r\nContent-Length: 99999999999\r\n\r\n"), std::string("0/413"));
    CB_CHECK_EQ(served("POST /call HTTP/1.1\r\nContent-Length: five\r\n\r\n"), std::string("0/400"));
    CB_CHECK_EQ(served("NONSENSE\r\n\r\n"), std::string("400"));
    CB_CHECK_EQ(served("GET / HTTP/1.1\r\nX: " + std::string(http::kMaxHead + 10, 'a')), std::string("431"));
    CB_CHECK_EQ(served("POST /call HTTP/1.1\r\nContent-Length: 10\r\n\r\nshort"), std::string("0/-1"));   // the client left
});

CB_TEST("ui.http.reasons_and_token_comparison", [] {
    CB_CHECK_EQ(std::string(http::reason(404)), std::string("Not Found"));
    CB_CHECK_EQ(std::string(http::reason(431)), std::string("Request Header Fields Too Large"));
    CB_CHECK_EQ(std::string(http::reason(200)), std::string("OK"));
    CB_CHECK(http::same_text("secret", "secret"));
    CB_CHECK(!http::same_text("secret", "secreT"));
    CB_CHECK(!http::same_text("secret", "secret2"));
    CB_CHECK(!http::same_text("", "x"));
});
