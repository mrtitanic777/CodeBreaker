// engine/argument_sizes.hpp -- how many bytes of arguments the functions a module calls remove, read from the headers and the
// code of the modules that export them (symbols/api_arguments). The lane kit's environment holds one; a command that needs only
// these answers makes its own over the kit's corpus and knowledge, without the rest of the environment.
#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace cb::base {
class Corpus;
}
namespace cb::knowledge {
class Knowledge;
}

namespace cb::engine {

// How many bytes of arguments the functions a module calls remove, read from the headers and the code of the modules that export them
// (symbols/api_arguments), and what is found of a module from them: the 32-bit and the 16-bit tables, the stubs of a flat thunk.
class ArgumentSizes {
public:
    ArgumentSizes(base::Corpus& corpus, knowledge::Knowledge& knowledge);
    ~ArgumentSizes();

    std::optional<std::uint32_t> stack_bytes(std::string_view dll, std::string_view name);
    std::optional<std::int64_t> argc(std::string_view dll, std::string_view name);
    // The same of a module that lies in `folder`, read from its code: for one the corpus has not got. `name` may be a number: "#22".
    std::optional<std::int64_t> argc_in(const std::filesystem::path& folder, std::string_view dll, std::string_view name);
    std::optional<std::uint32_t> header_bytes(std::string_view name);
    // Bytes the function at `rva` of a PE module removes (read from its returns).
    std::optional<std::uint32_t> pe_function_pop(const std::filesystem::path& module, std::uint32_t rva);
    // The 16-bit table: "USER.@171" or "USER_171".
    std::optional<std::uint32_t> win16_bytes(std::string_view api);
    // The same for a call of `original`, by its own Windows: USER, KERNEL and GDI kept their numbers from Windows 1 on, but not each function its arguments.
    // A module made for Windows 1 or 2 is told what the modules of its product say, where those are as old, or the modules beside it; else nullopt.
    std::optional<std::uint32_t> win16_bytes_for(const std::filesystem::path& original, std::string_view api);
    // Whether `original` is a 16-bit module made for Windows 1 or 2.
    bool before_windows3(const std::filesystem::path& original);
    // The sizes found so far for the 16-bit exports, as text (what a cache of the gate's verdicts is keyed by).
    std::string win16_table_text();
    // The starts of the functions the thunk compiler generated in a flat-thunk module.
    std::vector<std::uint64_t> flat_thunk_stubs(const std::filesystem::path& module);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace cb::engine
