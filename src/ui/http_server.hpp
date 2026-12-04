// ui/http_server.hpp -- what the two HTTP servers share: the MCP transport (mcp_http.cpp) and the service (serve.cpp) read
// requests with one reader, held to one set of limits.
//
// The head is the request line and the headers: a few hundred bytes in practice, so 64 KiB is generous. A body is a JSON-RPC
// message or a command's arguments (names, paths, addresses); 4 MiB is far above any real one and small enough that a handful of
// connections cannot exhaust memory. A client that sends nothing for 30 seconds is let go, and so many connections at once is a
// client gone wrong.
//
// A request is read in two steps, so that a server can turn it away from its head alone (a missing token) before a byte of the
// body is read or kept:
//
//     http::Reader in(socket);
//     http::Request req;
//     if (const int status = in.read_head(req); status != 0) ...   // -1: the connection ended; else the status to refuse with
//     ... look at req.method, req.path, req.header("host") ...
//     if (const int status = in.read_body(req); status != 0) ...
#pragma once

#include <chrono>
#include <cstddef>
#include <functional>
#include <map>
#include <string>
#include <string_view>

namespace cb::net {
class Socket;
}

namespace cb::ui::http {

inline constexpr std::size_t kMaxHead = 64u * 1024u;
inline constexpr std::size_t kMaxBody = 4u * 1024u * 1024u;
inline constexpr std::size_t kMaxConnections = 64;
inline constexpr std::chrono::seconds kRequestTime{30};

struct Request {
    std::string method, path, body;
    std::map<std::string, std::string, std::less<>> headers;   // lower-case names
    // The header's value, or "" when the request has none.
    const std::string& header(std::string_view name) const;
};

// The request line and headers of `head` (the bytes before the blank line) into `req`; false when the first line is not
// "<method> <path> ...".
bool parse_head(std::string_view head, Request& req);

// One connection's incoming bytes. A keep-alive connection reads request after request from the same Reader (bytes past one
// request are the start of the next).
class Reader {
public:
    // `keep_waiting` is asked when a receive times out: true receives again (a server that looks at a stop request or a
    // deadline between receives); unset, a timeout ends the connection.
    explicit Reader(net::Socket& socket, std::function<bool()> keep_waiting = {});

    // The next request's head into `req`: 0 when it was read, -1 when the connection ended first, else the status to refuse
    // the request with (400 a first line that is not a request, 431 a head over kMaxHead).
    int read_head(Request& req);
    // The body its Content-Length gives (none: empty), after read_head: 0, -1, or 400 (a Content-Length that is not a
    // number) or 413 (over kMaxBody, refused before a byte of the body is kept).
    int read_body(Request& req);

private:
    bool more();

    net::Socket& socket_;
    std::function<bool()> keep_waiting_;
    std::string buffer_;
    std::size_t head_end_ = 0;   // where the last head's blank line starts
};

// The reason phrase of a status ("Not Found"); "OK" for one this does not name.
const char* reason(int status);

// Whether `a` and `b` are the same, in a time that does not say how much of a token was right.
bool same_text(std::string_view a, std::string_view b);

}  // namespace cb::ui::http
