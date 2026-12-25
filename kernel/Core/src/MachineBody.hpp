// MachineBody: what a Machine object holds: the processor, and the lock its callers take turns by.
#pragma once

#include "Object.hpp"

#include "decompile/engine/pcode_emulator.hh"

#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace Core {

struct OpenedMachine {
    OpenedMachine(const std::filesystem::path& description, const std::vector<std::pair<std::string, int>>& variables)
        : processor(description, variables) {}
    cb::decompile::sleigh::Emulator processor;
    std::recursive_mutex lock;  // (a routine the machine calls may call it)
    bool hasCrashed = false;    // what it held is lost
};

struct MachineBody final : ObjectBody {
    explicit MachineBody(std::shared_ptr<OpenedMachine> opened) : machine(std::move(opened)) {}
    std::shared_ptr<OpenedMachine> machine;
};

}  // namespace Core
