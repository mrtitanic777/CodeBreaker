#include "build/front/placing.hpp"

#include <algorithm>
#include <cctype>

#include "build/front/lower.hpp"

namespace cb::build::front {

Convention convention_of(const Unit& unit, const FunctionType& type, Name name) {
    // (with `...` the caller alone knows how much there is)
    if (type.variadic) return Convention::Cdecl;
    if (type.convention != Convention::Default) return type.convention;
    // (main is called as C calls, whatever the command line says)
    if (name != nullptr && (*name == "main" || *name == "wmain")) return Convention::Cdecl;
    return unit.target.convention;
}

const CallRules* rules_of(const Unit& unit, const FunctionType& type, Name name) {
    if (const auto known = unit.call_rules.find(name); known != unit.call_rules.end()) return known->second;
    return type.rules;
}

void needs_understood(const CallRules& rules) {
    if (!rules.not_understood.empty()) throw NotTaken("#pragma aux : not understood: '" + rules.not_understood + "'");
}
void needs_understood(const Unit& unit, const ValueDeclaration& d) {
    if (unit.call_rules.empty() || d.name == nullptr) return;
    if (const auto known = unit.call_rules.find(d.name); known != unit.call_rules.end()) needs_understood(*known->second);
}

std::string object_name(const Unit& unit, const ValueDeclaration& d) {
    if (d.link_name != nullptr) return *d.link_name;
    const std::string& name = *d.name;
    if (const auto rules = unit.call_rules.find(d.name); rules != unit.call_rules.end() && !rules->second->name_pattern.empty()) {
        std::string out;
        for (const char c : rules->second->name_pattern) {
            if (c == '*') out += name;
            else out += c;
        }
        return out;
    }
    const auto upper = [&] {
        std::string s = name;
        std::ranges::transform(s, s.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
        return s;
    };
    const auto* f = as<FunctionDeclaration>(&d);
    if (f == nullptr) {
        const auto* const v = as<VariableDeclaration>(&d);
        return v != nullptr && v->is_pascal ? upper() : "_" + name;
    }
    const FunctionType& type = *f->function_type();
    const auto bytes = [&] {
        std::uint32_t n = 0;
        if (type.has_prototype || f->parameters.empty())
            for (const QualifiedType& p : type.parameters) n += (unit.types.size_of(p) + 3) & ~3u;
        else
            for (const ParameterDeclaration* p : f->parameters) n += (unit.types.size_of(p->type) + 3) & ~3u;
        return "@" + std::to_string(n);
    };
    switch (convention_of(unit, type, d.name)) {
    case Convention::Pascal: return upper();
    case Convention::Fastcall: return unit.target.is_16() ? "@" + name : "@" + name + bytes();
    case Convention::Stdcall: return unit.target.is_16() ? "_" + name : "_" + name + bytes();
    default: return "_" + name;
    }
}

Name segment_given(const VariableDeclaration& v) {
    const Based* const b = v.type.qualifiers.based;
    if (b != nullptr && b->kind == Based::Kind::Segment) return b->segment;
    // (#pragma data_seg is for variables with a first value)
    return v.segment;
}

bool is_far(const Unit& unit, const VariableDeclaration& v) {
    if (!unit.target.is_16() || (v.is_local && v.storage != Storage::Static)) return false;
    if (const Name s = segment_given(v)) return *s != "_CODE" && *s != "_DATA" && *s != "_CONST" && *s != "_STACK";
    const Distance d = v.type.qualifiers.distance;
    if (d == Distance::Far) return true;
    const auto* a = as<ArrayType>(v.type.type);
    if (d == Distance::Huge) return a != nullptr;       // (of anything else it says nothing)
    if (d == Distance::Near || !unit.target.far_data()) return false;
    // An array of a size nobody gives here may be anywhere.
    if (a != nullptr && !a->count && !v.is_defined) return true;
    return unit.types.size_of(v.type) > static_cast<std::uint32_t>(unit.target.data_threshold);
}

}  // namespace cb::build::front
