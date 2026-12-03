// ui/http_limits.hpp -- what the two HTTP readers (the MCP transport in mcp_http.cpp and the service in serve.cpp) accept from a client.
//
// The head is the request line and the headers: a few hundred bytes in practice, so 64 KiB is generous. A body is a JSON-RPC message or a
// command's arguments (names, paths, addresses); 4 MiB is far above any real one and small enough that a handful of connections cannot
// exhaust memory. A client that sends nothing for 30 seconds is let go, and so many connections at once is a client gone wrong.
#pragma once

#include <chrono>
#include <cstddef>

namespace cb::ui::http_limits {

inline constexpr std::size_t kMaxHead = 64u * 1024u;
inline constexpr std::size_t kMaxBody = 4u * 1024u * 1024u;
inline constexpr std::size_t kMaxConnections = 64;
inline constexpr std::chrono::seconds kRequestTime{30};

}  // namespace cb::ui::http_limits
