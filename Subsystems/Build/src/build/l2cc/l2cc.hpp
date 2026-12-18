// build/l2cc/l2cc.hpp -- L2 compiled by x86cc: a C unit's functions, held as translate::ir trees, compiled with their bodies
// lowered through the front end's own semantic actions rather than written as C and read back (docs/design/compiler-tools.md, "Compiling from L2", seam 1).
//
//     l2cc::Unit unit{.header = "", .functions = {add}};               // `add`: an ir MethodDecl
//     l2cc::Result r = l2cc::compile(x86cc::Target::i386, unit, "add.c", {"-bt=nt", "-zq"}, folder);
//     if (!r.declined.empty()) ...   // a construct the lowering has not got yet: nothing was compiled
//     if (!r.failed.empty()) ...     // the front end refused a call: the object is not to be used
//
// The unit's text is its header and, for each function, the head of its definition with an empty body (`int add(int a, int b)
// {}`): the declarations go through the front end's declaration parser as the text path's do, and each body comes from the
// tree. A function whose tree matches the text path's C gives the same object as it.
#pragma once

#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include "build/x86cc/x86cc.hpp"
#include "translate/ir.hpp"
#include "translate/native_l2.hpp"

namespace cb::build::l2cc {

using Words = std::map<std::string, std::string, std::less<>>;

struct Unit {
    std::string header;                                // the unit's declarations, as C text (an L2 Module's `header`)
    std::vector<translate::ir::Node*> functions;       // MethodDecls
    // The text of a function's definition with its statements left out: its head, `{`, the declarations of its locals and `}`, as
    // the text path writes them (the C back end's own spelling of every type). A function not here gets `head(...) {}`.
    std::map<std::string, std::string, std::less<>> definitions;
    // The 16-bit build's period spelling (decompile/period16): the casts' types as WORD, LONG ..., the decompiler's CONCAT22 and
    // CONCAT11 as MAKELONG and MAKEWORD -- what the text the build compiles says.
    bool period16 = false;
    // What the C back end wrote otherwise than a function's tree spells it (its passes' marks: a node written as other text, a
    // cast's type, a statement left out, a line written before or after one), by function: those nodes are built from that text,
    // read as C as a macro's list is -- the very text the text path compiles there.
    std::map<std::string, std::vector<translate::native_l2::Handed>, std::less<>> handed;
    // What the build's own text passes wrote in place of a word of a function's text (by function): a name or a literal as the
    // tree's text spells it (`func_0x00011234`, `in_AX`, `0x4031a0`), each of its uses written as that text (`sub_11_1234`, `0`,
    // `((int4)&DAT_004031a0)`) -- read as C as a handed text is, in the tree's nodes and in the passes' texts alike.
    std::map<std::string, Words, std::less<>> words;
};

struct Result {
    std::vector<std::string> declined;   // "<function>: <what>", one for each function the lowering cannot take yet
    std::string failed;                  // "<function>: <why>": a call the front end refused
    std::string text;                    // the unit's text, as compiled
    x86cc::Run run;                      // the compile (when nothing was declined)
    std::size_t types_made = 0;          // the casts' types the front end made from the tree's parts
    std::size_t types_read = 0;          // ... and those it read from their text (a base it cannot take without reading it)
    std::size_t handed = 0;              // the nodes built from the text the C back end's passes gave them (Unit::handed)
};

// What of a function's body the lowering cannot take yet (the first construct, in words), or empty when it can take all of it.
// `handed`: what the C back end wrote otherwise than the tree spells it (Unit::handed): those nodes are taken as their text.
std::string declines(const translate::ir::Node* function, x86cc::Target target,
                     const std::vector<translate::native_l2::Handed>* handed = nullptr);

// The head of a function's definition as C (`int add(int a, int b)`), from its L2 signature; empty when a type has no C
// spelling here yet.
std::string head(const translate::ir::Node* function, x86cc::Target target);

// The unit compiled in `folder` from a file named `file` (written there), with x86cc's `args` (the file's name is added).
Result compile(x86cc::Target target, const Unit& unit, const std::string& file, const std::vector<std::string>& args,
               const std::filesystem::path& folder, const std::map<std::string, std::string>& environment = {});

}  // namespace cb::build::l2cc
