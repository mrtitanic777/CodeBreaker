// build/l2cc/measure.hpp -- a module build's functions compiled again through L2, against the build's own final text
// (docs/design/compiler-tools.md, "Compiling from L2"): the corpus measured on the real build path, with the module's header, its options and its passes.
//
//     l2cc::Measured m = l2cc::measure(x86cc::Target::i86, header, functions, folder, env, {.period16 = true});
//     std::cout << l2cc::report("lzexpand.dll", m);
//
// Each function is one of: the same object both ways; different (a bug, never accepted); declined by the lowering (what);
// rewritten (its final text is not its tree's: the module's passes, which write text, or the build's text passes changed it --
// the tree then does not hold what the build compiled, and the L2 way is not tried); or not compiled from its text either.
// Nothing here changes what the build makes: CB_L2CC_MEASURE=1 asks a module build for it, beside its own compiles.
#pragma once

#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include "build/x86cc/x86cc.hpp"
#include "translate/ir.hpp"
#include "translate/native_l2.hpp"

namespace cb::build::l2cc {

struct BuiltFunction {
    std::string name;
    const translate::ir::Node* tree = nullptr;   // the MethodDecl the build wrote its text from
    std::string tree_text;                       // the C back end's text of the tree alone (no module passes), spelled as built
    std::string passed_text;                     // ... with the module's passes, as the back end wrote it for the build
    std::string text;                            // what the build compiled (after its own text passes), without the header's include
    std::vector<std::string> flags;              // the compiler's options for it (the file's name is added)
    // What the C back end's passes wrote otherwise than the tree spells it (l2cc::Unit::handed), when the build kept it.
    const std::vector<translate::native_l2::Handed>* handed = nullptr;
    // What the build's own text passes wrote in place of a word of the function's text (l2cc::Unit::words): calls by address
    // named, the unspecified AX result, addresses relocated.
    std::map<std::string, std::string, std::less<>> words;
    bool stand_in = false;   // the build's text did not compile and it compiled a stand-in instead: not the tree's, not tried
};

struct Spelling {
    bool period16 = false;   // the 16-bit build's period spelling (decompile/period16): WORD, MAKELONG ...
};

struct Measured {
    std::size_t same = 0, different = 0, text_fails = 0;
    std::map<std::string, std::size_t> declined;    // what the lowering declined, how many
    std::map<std::string, std::size_t> rewritten;   // what made the final text other than the tree's, how many
    std::vector<std::string> differing;
    std::map<std::string, std::vector<std::string>> functions;   // the functions declined or rewritten, by what
    double l2_ms = 0, text_ms = 0;                  // the compiles of those that are the same, each way
    std::size_t types_made = 0, types_read = 0;
    std::size_t same_rewritten = 0;   // of the same: statements the passes wrote otherwise, compiling to the same code as the tree's
    std::size_t own_heads = 0;   // of the same: with the head and locals of the build's text, not the tree's (the statements the same)
    std::size_t with_handed = 0, handed = 0;   // of the same: built with nodes as the C back end's passes wrote them, and how many
    std::size_t with_words = 0;   // of the same: built with words as the build's own text passes wrote them (BuiltFunction::words)
};

// The functions compiled both ways in `folder` (each in its own subfolder, removed after), each from a file of the same name and
// time, with the header's text as m.h beside it.
Measured measure(x86cc::Target target, const std::string& header, const std::vector<BuiltFunction>& functions,
                 const std::filesystem::path& folder, const std::map<std::string, std::string>& environment, Spelling spelling);

std::string report(const std::string& module, const Measured& m);

}  // namespace cb::build::l2cc
