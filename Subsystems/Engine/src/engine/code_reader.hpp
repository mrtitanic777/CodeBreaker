// engine/code_reader.hpp -- the code of a module as the analyses see it: a function's instructions or the ones from an address, and what refers to
// an address, each line carrying what its instruction refers to (a function, an import by name, a string).
//
//     engine::Surroundings s(config, corpus);
//     engine::code::Reader reader(s);
//     Json answer = reader.disasm(file, "100", 0);      // {"module", "addr", "how", "listing", ...}
//
// The `disassemble` command calls it directly, and the MCP server's `disasm`, `xrefs` and `locate` call the same functions: the engine does not know the server.
// A module is read once and kept for an hour. UsageError for a module this does not read (a driver, a file that is not a module) or an address it cannot place.
#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>

#include "core/json.hpp"
#include "engine/surroundings.hpp"

namespace cb::engine::code {

class Reader {
public:
    explicit Reader(Surroundings& surroundings);
    ~Reader();
    Reader(const Reader&) = delete;
    Reader& operator=(const Reader&) = delete;

    // The function at `addr` as decoded from its start (count 0), or `count` instructions read straight on from it (64 when count is 0).
    Json disasm(const std::filesystem::path& path, std::string_view addr, std::int64_t count);
    // What refers to an address or function, and what a function calls.
    Json xrefs(const std::filesystem::path& path, std::string_view addr);
    // The address as a number and where it is in a 32-bit module's file.
    std::optional<std::pair<std::int64_t, std::optional<std::int64_t>>> locate(const std::filesystem::path& path, std::string_view addr);

private:
    struct State;
    std::unique_ptr<State> state_;
};

}  // namespace cb::engine::code
