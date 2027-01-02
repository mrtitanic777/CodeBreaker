// decompile/cpp_l2.hpp -- a native C++ program's classes as L2: the class model (classes, bases, virtual functions in table order, data
// members, constructors, destructors, methods with `this`) made from the run-time type information and the decompiler's L2 of each
// function, in a Unit whose language is "cpp" (the conventions are in translate/backends/cpp17_tree/native.hpp). Every back end can read
// that; the C++17 back end's "cpp" rule set writes it as the C++ it was.
//
//     const Recovered r = recover({&classes64, nullptr, &image, &names, &by_va, &trees, &arena});
//     r.unit            the Unit (null when the program has no class of its own)
//     r.stats           what was recovered: classes, methods (virtual, constructors, destructors), free functions, fields
//
// What is done to a function's tree, in order: a function that is a class's (a slot of its own table, or a constructor or destructor: it
// stores the class's table into its first argument) takes `this`, its first argument; reads and writes through it at an offset are
// the data members at that offset (`this->f_18`); the stores of the table pointer are dropped (the compiler makes them); a call through
// the table is a virtual call; a call of a constructor on fresh memory is a `new` at that memory; the calls of operator new and delete
// and of the runtime's dynamic_cast are named so; an address of a string in the image is the string; a global of the image is a
// declared global with the value the image holds. A constructor that stores one table, after the constructors of its bases, is a C++
// constructor (the bases' calls its initialiser list); one that stores several (a base's inlined) is a method `ctor_<rva>` that does it
// all, called on the object `new` made. A destructor with several stores is split at them: each class's part is that class's.
#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "core/arena.hpp"
#include "decompile/catch_frames.hpp"
#include "decompile/describe.hpp"
#include "formats/pe.hpp"
#include "symbols/cpp_classes.hpp"
#include "l2/ir.hpp"

namespace cb::decompile::cpp_l2 {

using Va = std::int64_t;

struct Input {
    const symbols::cpp_classes::x64::Classes* classes64 = nullptr;   // one of the two: the program's type information
    const symbols::cpp_classes::x86::Classes* classes86 = nullptr;
    const formats::pe::Image* image = nullptr;
    const std::map<Va, std::string>* names = nullptr;                // every function the module names, by address (its own and the library's)
    const std::map<Va, std::string>* by_va = nullptr;                // the functions there is L2 for, by address
    const std::map<std::string, translate::ir::Node*>* trees = nullptr;   // their L2 (MethodDecl), by name
    const std::map<std::string, std::string>* std_calls = nullptr;   // how a call of an identified library function is written: its decorated name -> the C++ (config/symbols/std_calls.txt)
    Arena* arena = nullptr;                                          // the nodes made are in it
    std::string module;                                              // the program's name, for the Unit's path
    const std::map<std::string, std::string>* texts = nullptr;       // the decompiler's C of each function, by name (kept in MethodDecl::text)
    bool program = false;                                            // a C++ program with no class of its own (and no library call to name) is still written: its functions are all the unit holds
    bool trees_given = false;                                        // `trees` are the unit's to change: not asked for again, so not copied (a second copy of every function is a big program's memory twice)
    describe::Knowledge* knowledge = nullptr;
    const std::map<Va, std::string>* import_slots = nullptr;         // the imports by their slots: the name the engine gives each
    const std::map<Va, std::string>* identified = nullptr;           // the runtime library's functions identified by signature: their decorated names, by address                        // the system's functions' declarations: how many bytes of arguments an import takes
    const catches::Shown* catches = nullptr;                         // the functions whose catches the decompiler was shown as part of them
};

struct Stats {
    std::size_t classes = 0;
    std::size_t virtuals = 0;       // virtual functions declared (overrides included)
    std::size_t constructors = 0;   // C++ constructors
    std::size_t destructors = 0;
    std::size_t init_methods = 0;   // constructors that did a base's too (`ctor_<rva>`)
    std::size_t methods = 0;        // every function written as a member (virtuals, constructors, destructors, init methods)
    std::size_t free_functions = 0;
    std::size_t fields = 0;
    std::size_t globals = 0;
    std::vector<std::string> written;   // the functions (by the engine's name) the unit holds: members and free functions
    std::vector<std::string> omitted;   // the others, each "name: why" (the runtime's, the start-up code's, a funclet written in its function)
    std::size_t std_unwritten = 0;  // functions the program's own code reaches that call a function of the C++ library that no template says how to write
    std::size_t std_calls = 0;      // calls of the C++ library's functions (identified, not decompiled) written as the library's own
};

struct Recovered {
    translate::ir::Node* unit = nullptr;
    Stats stats;
};

Recovered recover(const Input& in);

}  // namespace cb::decompile::cpp_l2
