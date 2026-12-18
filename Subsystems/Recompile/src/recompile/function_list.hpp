// recompile/function_list.hpp -- the functions the recompiler writes, each with its size and name (recompile/discover; the types
// alone here, in the C++ the XenonRecomp fork compiles as, which hands its own list to the port for comparison).
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace cb::recompile::discover {

//     const FunctionList list = function_list(memory, imports, options);
//
// The functions the recompiler writes, each with its size and its name, from the image as the program loads it: XenonRecomp's
// analysis (its Recompiler::Analyse and XenonAnalyse's Function::Analyze, docs/xbox360/recompiler.md), here so that the one recompiler needs
// neither. In order:
//
//   * the save/restore helpers: one function for each register count, from __savegprlr_14 ... __restvmx_64 (`ListOptions::helpers`);
//   * the functions the configuration names (`ListOptions::functions`: what recompile/config finds that .pdata leaves out);
//   * every .pdata function not yet named (an all-zero entry is the table's padding);
//   * the SEH filter funclets the __C_specific_handler scope tables name, when one lies inside another function (nothing calls it, so
//     it gets an entry of its own, running to that function's end);
//   * code addresses in the data sections, inside a known function and right after a blr, padding or plain branch (callbacks only a
//     table points at): an entry of their own, to the end of the function they are in (a switch's case label is never one);
//   * every `bl` target in the code: inside a known function an entry running to its end, else a function as Function::Analyze sizes
//     it (stopped at the next known function);
//   * the gaps: what lies between the functions found is analysed into functions, a zero word being padding.
//
// With `non_volatile_as_local`, the functions that must keep r14-r31, f14-f31, v14-v31 and v64-v127 in the context are found too
// (`non_volatile_in_context`): the SEH parents (.pdata's exception flag), their filter and __finally funclets (the scope tables', and
// any function that builds its parent's frame from r12 before `mflr r12`), every caller of a funclet, and the save/restore helpers.
// A funclet reads its parent's non-volatile registers directly, so with those registers as locals it would read zeros.

// The image as the program loads it.
struct Memory {
    struct Section {
        std::string name;
        std::uint32_t va = 0;
        std::uint32_t size = 0;            // as far as the image holds it
        bool code = false;
    };
    std::uint32_t base = 0;
    std::vector<std::uint8_t> bytes;       // [base, base + size), with the import thunks as the recompiled program calls them
    std::vector<Section> sections;         // in address order

    // The big-endian word at `address`; 0 outside the image.
    std::uint32_t word(std::uint64_t address) const {
        if (address < base || address - base + 4 > bytes.size()) return 0;
        const std::size_t at = static_cast<std::size_t>(address - base);
        return (static_cast<std::uint32_t>(bytes[at]) << 24) | (static_cast<std::uint32_t>(bytes[at + 1]) << 16) |
               (static_cast<std::uint32_t>(bytes[at + 2]) << 8) | bytes[at + 3];
    }
    // Whether [address, address + count) lies inside one section.
    bool holds(std::uint64_t address, std::uint32_t count) const {
        for (const Section& s : sections) {
            if (address >= s.va && address - s.va + count <= s.size) return true;
        }
        return false;
    }
    // The first section of that name, or nullptr.
    const Section* section(std::string_view name) const {
        for (const Section& s : sections) {
            if (s.name == name) return &s;
        }
        return nullptr;
    }
};

// The names of a program's functions, by address. Several at one address are kept in the order they came; `find` gives the last one
// added there that has a size.
class Symbols {
public:
    struct Symbol {
        std::uint32_t size = 0;
        std::string name;
    };
    using Map = std::multimap<std::uint32_t, Symbol>;

    void add(std::uint32_t address, std::uint32_t size, std::string name) { map_.emplace(address, Symbol{size, std::move(name)}); }
    Symbol* find(std::uint32_t address) {
        Symbol* found = nullptr;
        for (auto [at, end] = map_.equal_range(address); at != end; ++at) {
            if (at->second.size != 0) found = &at->second;
        }
        return found;
    }
    const Symbol* find(std::uint32_t address) const { return const_cast<Symbols*>(this)->find(address); }
    bool contains(std::uint32_t address) const { return find(address) != nullptr; }
    // every one in address order, those at one address in the order they came
    Map::const_iterator begin() const { return map_.begin(); }
    Map::const_iterator end() const { return map_.end(); }
    std::size_t size() const { return map_.size(); }

private:
    Map map_;
};

// The entries of the compiler's register save/restore runs (0: the image has none).
struct Helpers {
    std::uint32_t restgprlr_14 = 0, savegprlr_14 = 0, restfpr_14 = 0, savefpr_14 = 0;
    std::uint32_t restvmx_14 = 0, savevmx_14 = 0, restvmx_64 = 0, savevmx_64 = 0;
};

// Whether a word is an instruction the recompiler can decode.
using Decodes = std::function<bool(std::uint32_t word)>;

struct ListOptions {
    Helpers helpers;
    std::map<std::uint32_t, std::uint32_t> functions;      // given functions: address -> size
    std::set<std::uint32_t> case_labels;                   // every switch table's case targets: never an entry of their own
    std::map<std::uint32_t, std::uint32_t> invalid_words;  // a word the code holds that is no instruction -> the bytes to step over there
    std::string symbol_suffix;                             // on the helpers' names (several modules in one program)
    std::string function_suffix;                           // on sub_<address> (modules that share a load address)
    bool non_volatile_as_local = false;                    // find non_volatile_in_context
    Decodes decodes;
};

struct ListedFunction {
    std::uint32_t base = 0;
    std::uint32_t size = 0;
    friend bool operator==(const ListedFunction& a, const ListedFunction& b) { return a.base == b.base && a.size == b.size; }
};

struct FunctionList {
    std::vector<ListedFunction> functions;                 // in address order
    Symbols symbols;                                       // the given ones (the imports) and every function's
    std::set<std::uint32_t> non_volatile_in_context;
    std::vector<std::string> log;                          // what the analysis has to say
};

// The functions of `image`. `symbols` are the names it starts with (the import thunks).
FunctionList function_list(const Memory& image, Symbols symbols, const ListOptions& options);

// The functions of `functions` that keep the non-volatile registers in the context (see above); `log` gets a line that counts them.
std::set<std::uint32_t> non_volatile_in_context(const Memory& image, const std::vector<ListedFunction>& functions, const Symbols& symbols,
                                                std::vector<std::string>& log);

// XenonAnalyse's Function::Analyze: the size of the function at `base`, its blocks followed (conditional branches both ways, a branch
// out of [base, base + limit) a tail call) to the furthest continuous one. A word that does not decode ends a block.
std::uint32_t analyze_size(const Memory& image, std::uint32_t base, std::uint32_t limit, const Decodes& decodes);

}  // namespace cb::recompile::discover
