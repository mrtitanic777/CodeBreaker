// cb-unity: alone (test helpers named for this module)
// What the decompiler's L2 (a function per document, in the decompiler's own types: calling conventions, flat and segmented pointers, `xunknownN`) can be
// carried to by the Java and C# back ends today. The functions of a real module (lz32, flat 32-bit) are taken through each back end and the answer pinned:
// the Java back end writes what its emulated memory carries and refuses the rest with the reason; the rule set c for C# refuses every function that has a pointer
// or a type of the decompiler's own, with the reason.
#include <map>
#include <set>

#include "core/arena.hpp"
#include "core/fs.hpp"
#include "core/json.hpp"
#include "core/testing.hpp"
#include "core/text.hpp"
#include "translate/backends/java.hpp"
#include "translate/l2.hpp"
#include "translate/rules/c_csharp.hpp"

namespace {

namespace dl2 = cb::translate;
namespace stdfs = std::filesystem;

// The functions of lz32 as one Unit (a program's functions call each other).
std::vector<dl2::ir::Node*> dc_units(cb::Arena& arena) {
    dl2::ir::Unit unit;
    unit.lang = "c";
    std::set<std::string> seen;
    const std::string text = cb::fs::read_text(cb::testing::data_path("translate/testdata/l2_decompiler_lz32.jsonl"));
    for (const std::string_view line : cb::text::lines(text)) {
        if (cb::text::trim(line).empty()) continue;
        dl2::ir::Node* function = dl2::l2::from_json(arena, cb::json::parse(line));
        const std::string name = dl2::ir::get<dl2::ir::MethodDecl>(function)->name.value_or("");
        if (seen.insert(name).second) unit.types.push_back(function);   // (a name is one function)
    }
    return {dl2::ir::make(arena, std::move(unit))};
}

}  // namespace

CB_TEST("translate.decompiled.the_flat_functions_of_a_module_are_carried_or_refused_with_a_reason", [] {
    cb::Arena arena;
    std::vector<dl2::ir::Node*> units = dc_units(arena);
    const std::size_t functions = dl2::ir::get<dl2::ir::Unit>(units[0])->types.size();
    CB_CHECK(functions > 50);
    // C#: the rule set c declines what it cannot carry, each function with its reason (the first it meets)
    const auto lowered = dl2::rules::c_csharp::lower(arena, units);
    std::set<std::string> refused;
    std::map<std::string, std::size_t> reasons;
    for (const std::string& d : lowered.declined) {
        const std::string where = d.substr(0, d.find(": "));
        if (!refused.insert(where).second) continue;
        const std::string why = d.substr(d.find(": ") + 2);
        ++reasons[why.starts_with("a call of ") ? std::string("a call of a function outside the program") : why.substr(0, why.find(" (") == std::string::npos ? 30 : why.find(" ("))];
    }
    for (const auto& [why, n] : reasons) std::cerr << "C#: " << n << " x " << why << std::endl;
    std::cerr << "C#: " << functions - refused.size() << " of " << functions << " functions carried" << std::endl;
    CB_CHECK(refused.size() < functions);    // (some are carried: the scalar ones)
    CB_CHECK(functions - refused.size() >= 5);   // (today: 5 of 91 carried; the 86 others call a function outside the module, use a pointer, a function pointer or goto)
    CB_CHECK(refused.size() > 0);                // (the pointers, function pointers and gotos are refused)
    // Java: the program is refused for the first function it cannot write, with the reason
    try {
        (void)dl2::backends::java::program(units, "Lz32");
        std::cerr << "Java: written" << std::endl;
    } catch (const dl2::backends::java::Refused& r) {
        std::cerr << "Java: refused: " << std::string(r.what()).substr(0, 200) << std::endl;
        CB_CHECK_EQ(std::string(r.what()), "no main function");   // (a module is a library of functions: the Java back end writes programs)
    }
});
