#include "build/front/target.hpp"

#include <algorithm>
#include <optional>

namespace cb::build::front {

Target Target::bits16(Model model) {
    Target t;
    t.model = model;
    return t;
}

Target Target::bits32() {
    Target t;
    t.machine = Machine::Bits32;
    t.model = Model::Flat;
    t.version = 900;
    t.processor = 4;
    t.packing = 8;
    return t;
}

namespace {

void model_switch(Target& t, std::string_view letters) {
    // /Alfw: code near (s) or far (l), data near (n), far (f) or huge (h), each by its own letter
    if (letters.find_first_of("slnfh") != std::string_view::npos) {
        const auto has = [&](char c) { return letters.find(c) != std::string_view::npos; };
        const bool far_code = has('l') || (t.far_code() && !has('s'));
        const bool huge = has('h'), far_data = huge || has('f') || (t.far_data() && !has('n'));
        t.model = huge ? Model::Huge : far_code ? (far_data ? Model::Large : Model::Medium) : far_data ? Model::Compact : Model::Small;
    }
    for (const char c : letters) {
        switch (c) {
        case 'T': t.model = Model::Tiny; break;
        case 'S': t.model = Model::Small; break;
        case 'M': t.model = Model::Medium; break;
        case 'C': t.model = Model::Compact; break;
        case 'L': t.model = Model::Large; break;
        case 'H': t.model = Model::Huge; break;
        case 'w': t.stack_is_elsewhere = true; break;
        case 'u': t.stack_is_elsewhere = t.loads_ds = true; break;
        default: break;
        }
    }
}

void code_switch(Target& t, std::string_view letters) {
    if (letters.starts_with('t')) {
        t.data_threshold = 0;
        for (const char c : letters.substr(1))
            if (c >= '0' && c <= '9') t.data_threshold = std::min(t.data_threshold * 10 + (c - '0'), 0x7FFF);
        if (letters.size() == 1) t.data_threshold = 256;
        return;
    }
    if (letters == "X") t.exceptions = true;
    if (letters == "R") t.type_information = true;
    if (letters == "D") t.exports_ds = Target::ExportsDs::DataGroup;
    if (letters == "A") t.exports_ds = Target::ExportsDs::Application;
    if (t.is_16() && (letters == "D" || letters == "A")) t.is_for_windows = true;
    if (t.is_16() && letters == "D") t.is_library = true;
    if (letters.starts_with('E')) {
        for (const char c : letters.substr(1)) {
            switch (c) {
            case 'a': t.exports_ds = Target::ExportsDs::Ax; break;
            case 'd': t.exports_ds = Target::ExportsDs::DataGroup; break;
            case 's': t.exports_ds = Target::ExportsDs::Stack; break;
            case 'e': t.names_exports = true; break;
            case 'f': t.all_exported = true; break;
            case 'm': t.marks_frames = true; break;
            case 'r': t.reduced_entry = true; break;
            default: break;
            }
        }
        return;
    }
    if (letters == "X" || letters == "R" || letters == "D" || letters == "A") return;
    for (const char c : letters) {
        if (c >= '0' && c <= '6') t.processor = c - '0';
        switch (c) {
        case 's': t.checks_stack = false; break;
        case 'y': t.functions_apart = true; break;
        case 'f': t.pools_texts = true; break;
        case 'e': t.checks_stack = true; break;
        case 'w': t.windows_entry = t.is_for_windows = t.is_16(); break;
        case 'W': t.reduced_entry = t.is_for_windows = t.is_16(); break;
        case 'q': t.marks_frames = t.is_16(); break;
        case 'd': t.convention = Convention::Cdecl; break;
        case 'c': t.convention = Convention::Pascal; break;
        case 'r': t.convention = Convention::Fastcall; break;
        case 'z': t.convention = Convention::Stdcall; break;
        default: break;
        }
    }
}

// Nothing is optimized until a switch asks for it. For 16 bits that is any that names a way to optimize, but not beside /Od; for 32 bits /Og.
// /Ox, /O1 and /O2 ask for it everywhere.
// For 32 bits /O1 and /O2 are /Gy and /Gf as well, unless /Od comes behind them. Inline functions are expanded with /Ox, /O1 and /O2, for 16 bits
// with any that optimizes, unless /Od comes behind them; what /Ob says holds wherever it stands.
void optimizing_switch(Target& t, std::string_view letters, bool& is_forbidden, bool& is_for_linker, std::optional<int>& inline_level) {
    // (/Ob2, or among others: /Oxb2)
    if (const std::size_t b = letters.find('b'); b != std::string_view::npos && b + 1 < letters.size() && letters[b + 1] >= '0' && letters[b + 1] <= '2') inline_level = letters[b + 1] - '0';
    if (letters == "1" || letters == "2") {
        is_for_linker = !t.is_16();
        t.favours_size = letters == "1";
        t.intrinsics = letters == "2";
        t.reads_pointers_once = t.is_16();
        t.checks_stack = false;
        t.optimizes = true;
        t.inline_level = 1;
    }
    for (const char c : letters) {
        if (c == 'g' && !t.is_16()) t.optimizes = true;
        if (t.is_16() && (c == 'e' || c == 'x')) t.reads_pointers_once = true;
        if (t.is_16() && !is_forbidden && std::string_view("acegilstwz").find(c) != std::string_view::npos) {
            t.optimizes = true;
            t.inline_level = 1;
        }
        switch (c) {
        case 'd':
            t.optimizes = is_for_linker = false;
            t.inline_level = 0;
            is_forbidden = true;
            break;
        case 'i': t.intrinsics = true; break;
        case 'p': t.exact_floats = true; break;
        case 's': t.favours_size = true; break;
        case 't': t.favours_size = false; break;
        case 'h': t.is_shortest = true; break;
        case 'y': t.keeps_frame = letters.ends_with("y-"); break;
        case 'x':
            t.optimizes = t.intrinsics = true;
            t.checks_stack = false;
            t.inline_level = 1;
            break;
        default: break;
        }
    }
}

}  // namespace

int Target::version_of(std::string_view number) { return number == "11" ? 800 : number == "20" || number == "21" ? 900 : number == "40" ? 1000 : 0; }

Target Target::of_switches(std::string_view switches, Machine machine) {
    Target t = machine == Machine::Bits16 ? bits16() : bits32();
    t.optimizes = false;
    bool is_forbidden = false;      // /Od was there
    bool is_for_linker = false;        // /O1 or /O2 was
    std::optional<int> inline_level;    // /Ob was
    bool is_general = false;            // /vmg was: without it the others say nothing
    MemberPointers general = MemberPointers::Any;
    while (!switches.empty()) {
        const std::size_t start = switches.find_first_not_of(' ');
        if (start == std::string_view::npos) break;
        switches.remove_prefix(start);
        const std::string_view word = switches.substr(0, switches.find(' '));
        switches.remove_prefix(word.size());
        if (word.size() < 2 || (word[0] != '/' && word[0] != '-')) continue;
        const std::string_view rest = word.substr(2);
        switch (word[1]) {
        case 'A': model_switch(t, rest); break;
        case 'G': code_switch(t, rest); break;
        case 'O': optimizing_switch(t, rest, is_forbidden, is_for_linker, inline_level); break;
        case 'N': t.is_rebuild |= rest == "F"; break;
        case 'v':
            if (rest == "mb") is_general = false;
            if (rest == "mg") is_general = true;
            if (rest == "ms") general = MemberPointers::Single;
            if (rest == "mm") general = MemberPointers::Multiple;
            if (rest == "mv") general = MemberPointers::Any;
            if (rest == "d0" || rest == "d1") t.without_displacements = rest == "d0";
            if (const int version = rest.starts_with('c') && !t.is_16() ? version_of(rest.substr(1)) : 0; version != 0) t.version = version;
            break;
        case 'F':
            if (rest == "Pi87" || rest == "Pc87") t.floats = Floats::Inline;
            else if (rest == "Pi") t.floats = Floats::Emulated;
            else if (rest == "Pa" || rest == "Pc") t.floats = Floats::Calls;
            break;
        case 'J': t.char_is_unsigned = true; break;
        case 'Z':
            if (rest == "a") t.extensions = false;
            if (rest == "e") t.extensions = true;
            if (rest.starts_with('p')) t.packing = rest.size() > 1 ? (rest == "p16" ? 16 : rest[1] - '0') : 1;
            break;
        default: break;
        }
    }
    // (what a version had not: 1.10 no exceptions, only 4.0 type information)
    if (!t.is_16()) {
        t.exceptions &= t.version >= 900;
        t.type_information &= t.version >= 1000;
    }
    if (is_for_linker && !t.is_rebuild) t.functions_apart = t.pools_texts = true;
    if (is_general) t.member_pointers = general;
    t.joins_texts = t.pools_texts || t.is_rebuild;
    t.gives_registers = !t.is_rebuild || (t.is_shortest && t.favours_size);
    t.inline_level = t.is_rebuild ? 0 : inline_level.value_or(t.inline_level);
    return t;
}

}  // namespace cb::build::front
