// core/http_exchange.hpp -- what of an HTTP download is the same whatever carries the bytes: the parts of a URL, the request, the response and the
// redirects. http_posix.cpp carries them over OpenSSL, http_own.cpp over CodeBreaker's own TLS (tls.hpp); callers use http.hpp.
//
// One request per connection (Connection: close): the body is what comes before the server closes, or the chunks of a chunked one.
#pragma once

#include <functional>
#include <string>
#include <string_view>

#include "core/bytes.hpp"
#include "core/http.hpp"

namespace cb::http {

struct Url {
    bool secure = false;
    std::string host;
    std::string port;
    std::string target;   // the path and the query, "/" at least
};

// What a server sent until it closed the connection. `whole`: it said itself that this is the end (TLS's close_notify); without that, and without
// a length in the response, a body that was cut would look complete.
struct Received {
    std::string bytes;
    bool whole = true;
};

[[noreturn]] void fail(std::string_view url, int status, unsigned long os_code, const std::string& what);

// Sends `request` to the URL's host and gives all that comes back; an HttpError about `url` if it cannot.
using Carrier = std::function<Received(std::string_view url, const Url& to, std::string_view request)>;

// The body of the response to GET url. Redirects are followed as WinHTTP follows them (never from https to http).
Bytes get_over(const Carrier& carry, std::string_view url, const Options& options);

#ifdef _WIN32
namespace own {

// http::get on CodeBreaker's own TLS, without WinHTTP: for a Windows before 10 (http_win.cpp chooses). It uses no proxy.
Bytes get(std::string_view url, const Options& options);

}  // namespace own
#endif

}  // namespace cb::http
