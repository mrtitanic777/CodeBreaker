// decompile/kernel_workers.hpp -- the decompiler in worker processes, each with a kernel of its own (Worker.exe).
//
//     if (const auto worker = kernel_workers::worker_for(program))
//         auto made = kernel_workers::decompile(*worker, languages, request, functions, finished);
//
// For what the kernel in this process is not asked (kernel_programs.hpp): a whole module, shared among processes, and the processors it
// is not yet trusted with. A worker is kept after its request for the next one, so its start is paid once and not for every 64
// functions. Each request opens its description afresh: what a function decompiles to never depends on which worker it fell to.
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>

#include "core/core16_types.hpp"

namespace cb::decompile::kernel_workers {

using Va = core16::Va;

struct Request {
    std::filesystem::path description;
    bool structures = false, l2 = false, frame16 = false;
    std::uint32_t max_instructions = 0;   // 0: the engine's own
};

struct Made {
    std::string text;    // as decompiler.exe writes it
    std::string notes;   // the functions that are lost, a line each
    bool whole = true;   // none is
};

// Worker.exe beside `program` (decompiler.exe) when it may do its work: no setting of the program's own is in force.
std::optional<std::filesystem::path> worker_for(const std::filesystem::path& program);

// The wanted functions, in the description's order. `finished` is called after each, on this thread. A worker that ends part way costs the
// function it was at; another goes on after it. nullopt when no worker starts or none opens the description: the caller starts the program.
std::optional<Made> decompile(const std::filesystem::path& worker, const std::filesystem::path& languages, const Request& request,
                              std::span<const Va> wanted, const std::function<void()>& finished);

// Ends the workers kept for the next request: for a program that asks for no more and needs the memory (50 to 100 MB each after a large module).
void end_idle();

}  // namespace cb::decompile::kernel_workers
