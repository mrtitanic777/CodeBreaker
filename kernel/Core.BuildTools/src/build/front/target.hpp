// What a translation unit is compiled for: the processor, the memory model, the compiler whose rules hold, and the sizes that follow.
#pragma once

#include <cstdint>

namespace cb::build::front {

enum class Machine : std::uint8_t { Bits16, Bits32 };

enum class Language : std::uint8_t { C, Cpp };

// Where something is, seen from the code: _near, _far and _huge. Default: what the memory model says.
enum class Distance : std::uint8_t { Default, Near, Far, Huge };

// How a function takes its arguments.
enum class Convention : std::uint8_t {
    Default,     // the command line's (/Gd, /Gr, /Gz, /Gc)
    Cdecl,
    Stdcall,
    Pascal,      // _pascal, _fortran
    Fastcall,
    Thiscall,    // a member function of 32 bits: `this` in ECX
    Registers,   // #pragma aux: the registers it names
};

// The memory models: /AT, /AS, /AM, /AC, /AL, /AH; Flat has 32 bits.
enum class Model : std::uint8_t { Tiny, Small, Medium, Compact, Large, Huge, Flat };

struct Target {
    Machine machine = Machine::Bits16;
    Model model = Model::Small;
    Language language = Language::C;
    int version = 800;                  // _MSC_VER: 800 is Visual C++ 1.52c, 900 is 2.0, 1000 is 4.0
    int processor = 0;                  // 0 ... 5: /G0 ... /G5
    int packing = 2;                    // /Zp<n>: 2 bytes for 16-bit code, 8 for 32-bit code
    bool char_is_unsigned = false;      // /J
    bool extensions = true;             // /Ze; false: /Za
    bool stack_is_elsewhere = false;    // /Aw, /Au: SS is not DS
    bool loads_ds = false;              // /Au: every function sets DS
    bool exceptions = false;            // /GX
    bool type_information = false;      // /GR
    Convention convention = Convention::Cdecl;

    static Target bits16(Model model = Model::Small);
    static Target bits32();

    bool is_16() const { return machine == Machine::Bits16; }
    bool is_cpp() const { return language == Language::Cpp; }
    bool far_code() const { return model == Model::Medium || model == Model::Large || model == Model::Huge; }
    bool far_data() const { return model == Model::Compact || model == Model::Large || model == Model::Huge; }

    // What a distance that is not written comes to.
    Distance of_data(Distance d) const { return d != Distance::Default ? d : model == Model::Huge ? Distance::Huge : far_data() ? Distance::Far : Distance::Near; }
    Distance of_code(Distance d) const { return d != Distance::Default ? d : far_code() ? Distance::Far : Distance::Near; }

    int int_size() const { return is_16() ? 2 : 4; }
    int pointer_size(Distance d) const { return is_16() && d == Distance::Near ? 2 : 4; }
    int data_pointer_size() const { return pointer_size(of_data(Distance::Default)); }
    int code_pointer_size() const { return pointer_size(of_code(Distance::Default)); }
};

}  // namespace cb::build::front
