// symbols/knowledge_tables.hpp -- what the symbol readers keep in a knowledge base, and ask of it.
//
//     symbols::prototype(kb, "win16", "KERNEL.GLOBALALLOC")   how the headers declare it: {returns, convention, parameters, header}
//     symbols::declaration(kb, "win16", "LZRead")             "int WINAPI LZRead(HFILE, void FAR *, int)"
//     symbols::spelling(kb, "GETDLGITEM")                     "GetDlgItem"
//     symbols::signature_match(kb, "win32", code)             the runtime-library function `code` is
//     symbols::win32_memory(kb), symbols::win16_memory(kb)    the memories the argument-size readers take
//
// The base (knowledge/package.hpp) keeps the rows and the header folders and knows nothing of what they mean; the tables made
// from them (the prototypes, the signatures) are made here and kept in the base's cache, once for as long as the base lives.
#pragma once

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/bytes.hpp"
#include "knowledge/package.hpp"
#include "symbols/api_arguments.hpp"
#include "symbols/prototypes.hpp"
#include "symbols/runtime_library.hpp"

namespace cb::symbols {

// ---- prototypes -----------------------------------------------------------------------------------------------
// The headers' declarations, read once and kept in the base (made again when the header folders change).
const prototypes::PrototypeTable& prototypes_of(knowledge::Knowledge& kb);
// How the headers declare a Windows function, or nullptr. Capitals do not matter.
const prototypes::Prototype* prototype(knowledge::Knowledge& kb, std::string_view platform, std::string_view name);
std::optional<std::string> declaration(knowledge::Knowledge& kb, std::string_view platform, std::string_view name);
std::string spelling(knowledge::Knowledge& kb, std::string_view name);

// ---- signatures -----------------------------------------------------------------------------------------------
// The runtime-library functions' signatures of a platform.
std::vector<runtime_library::SignatureRow> signatures(knowledge::Knowledge& kb, std::string_view platform);
// ... as the table they are looked up in, made once for as long as the base lives and shared by all who ask.
const runtime_library::SignatureTable& signature_table(knowledge::Knowledge& kb, std::string_view platform);
// ... for one program: on a computer with little memory it goes with the pointer, unless the base has it already.
std::shared_ptr<const runtime_library::SignatureTable> signature_table_for_one(knowledge::Knowledge& kb, std::string_view platform);
// The runtime-library function `code` starts with, or nullopt (win16 or win32).
std::optional<runtime_library::Identified> signature_match(knowledge::Knowledge& kb, std::string_view platform, ByteView code);

// ---- what the argument-size readers remember ------------------------------------------------------------------
// The headers' sizes and what scans of exports found, as the base keeps them; `scope` as win16_memory's: Windows 95's NTDLL has a
// RtlAllocateHeap that takes 8 bytes, and every program of Windows NT 4, whose own takes 12, was written with it.
std::unique_ptr<api_arguments::Win32Memory> win32_memory(knowledge::Knowledge& kb, std::string_view scope = {});
// The sizes found for 16-bit exports; `scope` is the product and way of reading the sizes belong to (their keys start
// with it, so another product's sizes are never taken for these). That none was found holds for this object alone, in both.
std::unique_ptr<api_arguments::Win16Memory> win16_memory(knowledge::Knowledge& kb, std::string_view scope = {});

}  // namespace cb::symbols
