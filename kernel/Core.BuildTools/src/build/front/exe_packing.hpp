// LINK's /EXEPACK: a finished DOS program in less room. It unpacks itself in memory when it starts.
#pragma once

#include <cstdint>
#include <vector>

namespace cb::build::front {

enum class Packing : std::uint8_t {
    Done,
    NothingWon,                             // too little of it can be packed: left as it was
    NotForDos,                              // another format, or none at all: left as it was
};

Packing pack_program(std::vector<std::uint8_t>& program);

}  // namespace cb::build::front
