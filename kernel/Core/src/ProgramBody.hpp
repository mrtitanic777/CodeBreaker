// ProgramBody: what a Program object holds. The program itself is shared with the threads decompiling it.
#pragma once

#include "Object.hpp"
#include "OpenedProgram.hpp"

#include <memory>
#include <utility>

namespace Core {

struct ProgramBody final : ObjectBody {
    explicit ProgramBody(std::shared_ptr<OpenedProgram> opened) : program(std::move(opened)) {}
    std::shared_ptr<OpenedProgram> program;
};

}  // namespace Core
