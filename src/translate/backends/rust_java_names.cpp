// translate/backends/rust_java_names.cpp -- reading the tree, and the names, literals and types of the Rust back end for Java (see rust_java.hpp).

#include <charconv>
#include <cmath>
#include <format>

#include "translate/backends/rust_java_internal.hpp"

namespace cb::translate::backends::rust_java::detail {

// ---- names ------------------------------------------------------------------------------------------------------------------

std::string member_ident(std::string_view name) { return rust_emit::member_ident(name); }

std::string ident(std::string_view name) {
    static const std::set<std::string_view> reserved = {
        // what the translation's own text uses bare
        "lit", "cat", "up", "same", "throw", "run", "fa", "new_array", "array_of", "new_array2", "new_array3", "instance_of", "try_catch", "catch_all",
        "rethrow", "jformat", "check_cast", "Str", "Ref", "Arr", "System", "Math", "StringBuilder", "Object", "Throwable", "Some", "None", "Ok", "Err", "Box",
        "Vec", "String", "Option", "Cell", "Flow", "Default", "main", "this", "flow", "ex"};
    std::string out;
    for (const char c : name) out.push_back(c == '$' ? '_' : c);
    if (reserved.contains(out) || rust_emit::is_keyword(out)) out.push_back('_');
    return out;
}

std::string join(const std::vector<std::string>& parts, std::string_view sep) { return rust_emit::join(parts, sep); }

std::string indent_of(std::size_t depth) { return rust_emit::indent_of(depth); }

std::string short_code(const ir::TypeP& type) {
    const std::string_view k = kind_of(type);
    if (is_prim_kind(k)) return std::string(k == "u16" ? "char" : k);
    if (k == "array") return short_code(elem_of(type)) + "_arr";
    if (k == "class") {
        const std::string_view n = class_name(type);
        if (n == "java.lang.String") return "str";
        const std::size_t dot = n.rfind('.');
        std::string s(dot == std::string_view::npos ? n : n.substr(dot + 1));
        for (char& c : s) {
            if (c == '$') c = '_';
        }
        return s;
    }
    return std::string(k);
}

std::string type_suffix(std::string_view kind) { return std::string(kind); }

std::string rs_string(std::string_view s) { return rust_emit::rs_string(s); }

std::string float_text(double value, bool single) { return rust_emit::float_text(value, single); }

}  // namespace cb::translate::backends::rust_java::detail
