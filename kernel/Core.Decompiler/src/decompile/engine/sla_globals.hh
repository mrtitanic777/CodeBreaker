// decompile/engine/sla_globals.hh -- what the readers of processor descriptions share with each other: the decompiler's core keeps the names of its attributes and the state
// of its XML parser in globals, so the first is set up once in a program and the second is used by one thread at a time (two readers made at once on two threads
// corrupted each other). The decoder (sleigh_reader.cc), the assembler (sleigh_assembler.cc) and the emulator (pcode_emulator.cc) all go through here.
#pragma once

#include <filesystem>
#include <mutex>
#include <sstream>
#include <string>

#include "decompile/engine/core/cpp/marshal.hh"
#include "decompile/engine/core/cpp/xml.hh"

namespace cb::decompile::sleigh {

inline void initialize_core() {
    static std::once_flag once;
    std::call_once(once, [] {
        ghidra::AttributeId::initialize();
        ghidra::ElementId::initialize();
    });
}

// The element that names a description file, as Sleigh::initialize wants it, kept in `store`.
inline void name_description(ghidra::DocumentStorage& store, const std::filesystem::path& sla) {
    static std::mutex parser;
    std::istringstream name("<sleigh>" + sla.generic_string() + "</sleigh>");
    const std::lock_guard<std::mutex> hold(parser);
    store.registerTag(store.parseDocument(name)->getRoot());
}

}  // namespace cb::decompile::sleigh
