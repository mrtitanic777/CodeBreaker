// recompile/import_names.cpp -- see import_names.hpp.
#include "recompile/import_names.hpp"

#include <unordered_map>

namespace cb::recompile {
namespace {

using ExportNames = std::unordered_map<std::uint32_t, std::string_view>;

#define XE_EXPORT(MODULE, ORDINAL, NAME, TYPE) {(ORDINAL), #NAME}
const ExportNames& xam_names() {
    static const ExportNames names = {
#include "recompile/xenonrecomp/XenonUtils/xbox/xam_table.inc"
    };
    return names;
}
const ExportNames& kernel_names() {
    static const ExportNames names = {
#include "recompile/xenonrecomp/XenonUtils/xbox/xboxkrnl_table.inc"
    };
    return names;
}
#undef XE_EXPORT

}  // namespace

std::string import_symbol(std::string_view library, std::uint32_t ordinal) {
    const ExportNames* names = library == "xam.xex" ? &xam_names() : library == "xboxkrnl.exe" ? &kernel_names() : nullptr;
    if (names != nullptr) {
        if (const auto found = names->find(ordinal); found != names->end()) return "__imp__" + std::string(found->second);
    }
    const std::string_view stem = library.substr(0, library.find('.'));
    return "__imp__" + std::string(stem.empty() ? "unknown" : stem) + "_Ordinal_" + std::to_string(ordinal);
}

}  // namespace cb::recompile
