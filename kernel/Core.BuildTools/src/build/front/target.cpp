#include "build/front/target.hpp"

#include <algorithm>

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
    if (letters == "X" || letters == "R" || letters == "D" || letters == "A") return;       // (/GD, /GA: only the entry of exported functions)
    for (const char c : letters) {
        if (c >= '0' && c <= '6') t.processor = c - '0';
        switch (c) {
        case 's': t.checks_stack = false; break;
        case 'f': t.pools_texts = true; break;
        case 'e': t.checks_stack = true; break;
        case 'w': case 'W': t.windows_entry = t.is_16(); break;
        case 'd': t.convention = Convention::Cdecl; break;
        case 'c': t.convention = Convention::Pascal; break;
        case 'r': t.convention = Convention::Fastcall; break;
        case 'z': t.convention = Convention::Stdcall; break;
        default: break;
        }
    }
}

void optimizing_switch(Target& t, std::string_view letters) {
    if (letters == "1" || letters == "2") {
        t.favours_size = letters == "1";
        t.intrinsics = letters == "2";
        t.checks_stack = false;
    }
    for (const char c : letters) {
        switch (c) {
        case 'd': t.optimizes = false; break;
        case 'i': t.intrinsics = true; break;
        case 'p': t.exact_floats = true; break;
        case 's': t.favours_size = true; break;
        case 't': t.favours_size = false; break;
        case 'h': t.is_shortest = true; break;
        case 'x':
            t.optimizes = t.intrinsics = true;
            t.checks_stack = false;
            break;
        default: break;
        }
    }
}

}  // namespace

Target Target::of_switches(std::string_view switches, Machine machine) {
    Target t = machine == Machine::Bits16 ? bits16() : bits32();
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
        case 'O': optimizing_switch(t, rest); break;
        case 'J': t.char_is_unsigned = true; break;
        case 'Z':
            if (rest == "a") t.extensions = false;
            if (rest == "e") t.extensions = true;
            if (rest.starts_with('p')) t.packing = rest.size() > 1 ? (rest == "p16" ? 16 : rest[1] - '0') : 1;
            break;
        default: break;
        }
    }
    return t;
}

}  // namespace cb::build::front
