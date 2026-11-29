// translate/rules/python_java.hpp -- the rule set python of the Java-shaped back ends (docs/EMIT_ALL_LANGUAGES.md, part 1): a Python module's units restated as
// Java-shaped L2, which the Java emitter (backends/java_l2) and the C back end (backends/c_java) write.
//
//     Arena arena;
//     python_java::Result r = python_java::lower(arena, units);       // copies: the units are not changed
//     // r.units: the module as a class of static methods, and `PyRun`, a class whose main prints each run_* answer as a line of JSON; r.runs: their names
//
// What it carries: int (the front end's proved i64: Java's long), bool, str (java.lang.String), list of those (java.util.List, made as an ArrayList), functions
// as static methods, `//` and `%` as Math.floorDiv and floorMod (Python's signs), len, str of an int, abs, min and max of two ints, str.upper and lower, list.append,
// indexing and for over a list, for over range, the usual statements and operators. An answer is an int, a bool, text or a list of ints or text; an exception
// ends the answer as {"error": ZeroDivisionError or IndexError}, as the judge's CPython driver prints it.
//
// What it declines, with the reason: floats (their text differs between the runtimes), dict, set, tuple, generators, classes, closures, big ints (the front end's
// py.int), str methods the table lacks, negative list indices.
#pragma once

#include <span>
#include <string>
#include <vector>

#include "core/arena.hpp"
#include "translate/ir.hpp"

namespace cb::translate::rules::python_java {

struct Result {
    std::vector<ir::Node*> units;       // in the arena given; Unit::lang "java"
    std::vector<std::string> declined;  // "where: reason"
    std::vector<std::string> runs;      // the module's run_* functions, in order
    std::string module;                 // the module's name (its class)
};

// `units`: the Unit of one Python module (Unit::lang "python").
Result lower(Arena& arena, std::span<ir::Node* const> units);

}  // namespace cb::translate::rules::python_java
