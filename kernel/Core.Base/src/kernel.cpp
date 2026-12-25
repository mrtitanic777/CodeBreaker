// base/kernel.cpp -- see kernel.hpp.
#include "base/kernel.hpp"

#include <format>
#include <optional>
#include <string>

#include "CbCore.h"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/log.hpp"
#include "core/sys.hpp"

namespace cb::base::kernel {

namespace {

struct Loaded {
    DynLib platform, core;   // (Platform first: Core needs it)
};

std::optional<Loaded> load() {
    constexpr std::string_view kEnding = sys::kWindows ? ".dll" : ".so";
    const std::filesystem::path folder = sys::module_file(reinterpret_cast<const void*>(&kernel::core)).parent_path();
    try {
        Loaded loaded{DynLib::load(folder / ("Platform" + std::string(kEnding))), DynLib::load(folder / ("Core" + std::string(kEnding)))};
        if (CB_SUCCEEDED(loaded.core.function<decltype(&KeInitialize)>("KeInitialize")())) return loaded;
        log::debug("kernel: Core does not start");
    } catch (const Error& e) {
        log::debug(std::format("kernel: {}", e.what()));
    }
    return std::nullopt;
}

}  // namespace

const DynLib* core() {
    static const std::optional<Loaded>* const kernel = new std::optional<Loaded>(load());   // (never unloaded: threads may still be in it at the end)
    return *kernel ? &(*kernel)->core : nullptr;
}

}  // namespace cb::base::kernel
