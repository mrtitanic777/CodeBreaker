// decompile/kernel_programs.hpp -- the decompiler inside the kernel (Core.dll's Dc functions), for a few functions at a time.
//
//     if (const auto text = kernel_programs::decompile(core, languages, {.key = ..., .description = ..., .structures = true}, wanted, told)) ...
//
// Starting decompiler.exe costs more than most functions do. The kernel is loaded once and keeps the last programs asked about open,
// so the next function of one of them costs only its own analysis. A whole large module still goes to processes (Decompiler::run_native).
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "core/core16_types.hpp"

namespace cb::decompile::kernel_programs {

using Va = core16::Va;

struct Request {
    std::string_view key;           // the same for the same description over the same bytes
    std::string_view description;
    bool structures = false, l2 = false, frame16 = false;
    std::uint32_t max_instructions = 0;   // 0: the engine's own
};

// decompiler.exe's own limits (engine/governor.cc), so a function gives up in the kernel where it does there.
inline constexpr std::uint32_t kMemoryMegabytes = 1536;
inline constexpr std::uint32_t kSecondsPerFunction = 120;

// Whether `program` is decompiler.exe with no setting of its own in force: then the kernel, here or in a worker, does the same work.
bool may_replace(const std::filesystem::path& program);

// Core.dll beside `program` (decompiler.exe) when the kernel may do its work: the description is of an x86 processor (for the others it is
// not yet shown that the order functions are asked in never matters) and no setting of the program's own is in force.
std::optional<std::filesystem::path> kernel_for(const std::filesystem::path& program, std::string_view description);

// The wanted functions as decompiler.exe writes them, in the description's order. nullopt when the kernel cannot say: it is not there, a
// function crashed it, or one was stopped by a limit that depends on what else runs. The caller then starts the program.
std::optional<std::string> decompile(const std::filesystem::path& core, const std::filesystem::path& languages, const Request& request,
                                     std::span<const Va> wanted, const std::function<void(std::size_t done)>& told);

}  // namespace cb::decompile::kernel_programs
