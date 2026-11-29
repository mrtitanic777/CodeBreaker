// sdk/runtime.hpp -- what every part of the SDK's implementation shares: the library's state (cb_init), the guard that turns an
// engine's exception into a cb_status and cb_last_error's message, and the handle types behind the opaque C names.
//
// src/sdk is the C interface of include/cb over the engines: it includes only their public faces (formats/inspect and the readers,
// formats/pe_functions, source/processors, decompile/decompiler and describe, engine/lane_kit ...; sdk.includes lists them) and adds no
// work of its own to a call: records point into the engines' own results, kept on the handle.
#pragma once

#include <atomic>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "cb/binary.h"
#include "cb/cb.h"
#include "cb/decompile.h"
#include "cb/disasm.h"
#include "core/bytes.hpp"
#include "formats/inspect.hpp"

namespace cb::engine {
class LaneKit;
}
namespace cb::sdk_impl {
struct Judged;   // judge.cpp
}

// ---- the handles ----------------------------------------------------------------------------------------------------------

struct cb_cancel {
    std::atomic<bool> requested{false};
};

struct cb_function {
    cb_binary* owner = nullptr;
    std::string name;
    cb_address address{};
};

struct cb_binary {
    std::filesystem::path file;                      // the file it was opened from; for one opened from memory, where on_disk wrote it ("" before)
    std::string path;                                // as the caller gave it (UTF-8), or the name of a file in memory
    std::optional<cb::Bytes> memory;                 // the bytes of a file opened from memory
    cb::formats::inspect::Description description;   // the readers' description; the records below point into it
    std::string arch;
    std::vector<cb_section> sections;
    std::vector<cb_import> imports;
    std::vector<cb_export> exports;
    std::vector<cb_resource> resources;
    std::vector<cb_symbol> symbols;
    std::deque<std::string> texts;                   // names the records need that the description does not hold ("#12")
    std::deque<cb_function> functions;               // every function given out (they never move)
    std::vector<cb_function*> listed;                // those cb_binary_function lists, in address order
    bool analyzed = false;
    std::optional<std::string> module_c;             // the whole module's C, once made (decompile.cpp)
    cb_module_info module_info{};
    std::shared_ptr<cb::sdk_impl::Judged> judged;    // what the judge said of it, once judged (judge.cpp)
};

namespace cb::sdk_impl {

// ---- the library's state --------------------------------------------------------------------------------------------------

// Whether cb_init has been called more often than cb_shutdown.
bool initialized();
// The data root and the state folder the first cb_init decided.
const std::filesystem::path& data_root();
const std::filesystem::path& state_dir();
// The engines' wiring (the decompiler and what it asks of the rest), made on first use, freed by the last cb_shutdown. The decompile
// calls hold decompile_lock() while they use it.
engine::LaneKit& kit();
std::mutex& decompile_lock();

// ---- errors ---------------------------------------------------------------------------------------------------------------

// Sets this thread's cb_last_error to "<call>: <message>" and returns `status`.
cb_status fail(cb_status status, std::string_view call, std::string_view message);
// CB_ERROR_NOT_INITIALIZED with the message that says to call cb_init, or CB_OK.
cb_status require_init(std::string_view call);

// The status an engine's exception stands for, with its message recorded for `call`.
cb_status from_exception(std::string_view call) noexcept;

// Runs `body` (which returns a cb_status) with every exception it throws turned into a status and a message.
template <class Body>
cb_status guarded(std::string_view call, Body&& body) noexcept {
    try {
        return body();
    } catch (...) {
        return from_exception(call);
    }
}

// ---- long calls ----------------------------------------------------------------------------------------------------------

// A call's cb_work: its progress told, its stop asked for (by the token, or by the callback's answer).
class Work {
public:
    explicit Work(const cb_work* work) : work_(work) {}
    // CB_ERROR_INVALID_ARGUMENT for a cb_work of a size this library does not know (NULL is none: CB_OK).
    static cb_status check(std::string_view call, const cb_work* work);
    // Tells the progress callback; true when the call is to stop.
    bool tell(const char* step, std::uint64_t done, std::uint64_t total);
    // Whether the call is to stop: the token was cancelled, or the callback said so.
    bool stopped() const;
    // CB_ERROR_CANCELLED, with a message saying what was kept.
    cb_status cancelled(std::string_view call, std::string_view kept) const;

private:
    const cb_work* work_ = nullptr;
    bool stop_ = false;
};

// A cb_string holding a copy of `text` (allocated so that cb_string_free frees it).
cb_string make_string(std::string_view text);

// The file a binary is on disk: its own, or for one opened from memory its bytes written once to the state folder under their digest.
const std::filesystem::path& on_disk(cb_binary& binary);

// ---- addresses ------------------------------------------------------------------------------------------------------------

cb_address to_c(const formats::inspect::Address& address);
formats::inspect::Address from_c(const cb_address& address);

}  // namespace cb::sdk_impl
