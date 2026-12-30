// What a translation unit is compiled for: the processor, the memory model, the compiler whose rules hold, and the sizes that follow.
#pragma once

#include <cstdint>
#include <string_view>

namespace cb::build::front {

enum class Machine : std::uint8_t { Bits16, Bits32 };

enum class Language : std::uint8_t { C, Cpp };

// Where something is, seen from the code: _near, _far and _huge. Default: what the memory model says.
// (Near32, 16 bits: a pointer of 4 bytes, an offset in the data segment that may be beyond 64 KB. Not Microsoft's: Windows 95's USER has such)
enum class Distance : std::uint8_t { Default, Near, Far, Huge, Near32 };

// How a function takes its arguments.
enum class Convention : std::uint8_t {
    Default,     // the command line's (/Gd, /Gr, /Gz, /Gc)
    Cdecl,
    Stdcall,
    Pascal,      // _pascal, _fortran
    Fastcall,
    Thiscall,    // a member function of 32 bits: `this` in ECX
};

// The memory models: /AT, /AS, /AM, /AC, /AL, /AH; Flat has 32 bits.
enum class Model : std::uint8_t { Tiny, Small, Medium, Compact, Large, Huge, Flat };

// How pointers to members are made (/vmb, /vmg with /vms, /vmm, /vmv): as each class needs it, or all in one form.
enum class MemberPointers : std::uint8_t { OfClass, Single, Multiple, Any };

struct Target {
    Machine machine = Machine::Bits16;
    Model model = Model::Small;
    Language language = Language::C;
    int version = 800;                  // _MSC_VER: 800 is Visual C++ 1.52c and, for 32 bits, 1.10; 900 is 2.0 and 2.1, 1000 is 4.0
    int processor = 0;                  // 0 ... 5: /G0 ... /G5
    int packing = 2;                    // /Zp<n>: 2 bytes for 16-bit code, 8 for 32-bit code
    bool char_is_unsigned = false;      // /J
    bool extensions = true;             // /Ze; false: /Za
    bool stack_is_elsewhere = false;    // /Aw, /Au: SS is not DS
    bool loads_ds = false;              // /Au: every function sets DS
    bool exceptions = false;            // /GX
    bool type_information = false;      // /GR
    Convention convention = Convention::Cdecl;
    MemberPointers member_pointers = MemberPointers::OfClass;
    bool without_displacements = false; // /vd0: no word before a virtual base says how far it has moved

    // How the code is made.
    bool optimizes = true;              // false: /Od, or no switch that asks for it
    bool favours_size = false;          // /Os, /O1
    bool reads_pointers_once = false;   // /Oe, which is in /Ox, /O1 and /O2 (16 bits): a store to something named is not taken to change a pointer in memory, wrong as that is
    bool is_shortest = false;           // /Oh, no switch of Microsoft's: shorter than its compiler makes it
    bool gives_registers = true;        // 32 bits: functions Microsoft's bytes are not known for get registers too; with /NF only with /Oh
    bool in_omf = false;                // /NF, no switch of Microsoft's: 32-bit code in OMF with the segments that has, and _segname, as a module's rebuild needs it
    bool asks_for_floats = true;        // an object whose code has floating numbers names __fltused; not with /NF, for a rebuild has no such library
    bool exact_floats = false;          // /Op: a floating number that is kept has no more digits than its type
    enum class Floats : std::uint8_t { Emulated, Inline, Calls };
    Floats floats = Floats::Emulated;   // 16 bits: /FPi, /FPi87 and /FPc87, /FPa and /FPc
    bool intrinsics = false;            // /Oi: the library's functions in place
    bool checks_stack = true;           // /Ge; false: /Gs
    bool keeps_frame = false;           // /Oy-, in 16 bits no switch of Visual C++ 1.52c: every function has its frame
    bool windows_entry = false;         // /Gw: far functions begin as Windows wants it
    bool is_for_windows = false;        // /GA, /GD, /Gw, /GW: _WINDOWS is defined ...
    bool is_library = false;            // ... and with /GD _WINDLL
    // /GD, /GA and /GE: what an exported far function sets DS to: nothing, AX (/GEa), DGROUP (/GD, /GEd), SS (/GEs), or with /GA SS but in _loadds.
    enum class ExportsDs : std::uint8_t { Nothing, Ax, DataGroup, Stack, Application };
    ExportsDs exports_ds = ExportsDs::Nothing;
    bool names_exports = false;         // /GEe: with /GA, too, the linker is told what is __export
    bool all_exported = false;          // /GEf: every far function begins so
    bool marks_frames = false;          // /GEm, /Gq: BP is odd where a far function pushes it
    bool reduced_entry = false;         // /GEr, /GW: exported ones as with /Gw, the others with their frame alone
    int data_threshold = 0x7FFF;        // /Gt<n>: larger variables have a segment of their own where data is far
    bool pools_texts = false;           // /Gf: equal texts are one
    bool joins_texts = false;           // ... those in one function: with /NF, too
    int inline_level = 0;               // /Ob0 ... /Ob2: 1 puts inline functions in the place of their calls, 2 others that are small too; not with /NF
    bool is_rebuild = false;            // /NF: a module rebuilt, the functions in their order
    bool names_code_segment = false;    // /NT: the code is not in the segment of the library's near routines
    bool functions_apart = false;       // /Gy, for 32 bits /O1 and /O2 too: the linker gets each function by itself (COMDAT), and leaves out those nothing calls

    // What cl's switches say: "/AM /G2sw /Oxs". Those that are nothing to the target are left alone.
    // The _MSC_VER of /vc<number>, a switch of ours: 11, 20, 21 and 40; 0 for any other.
    static int version_of(std::string_view number);
    static Target of_switches(std::string_view switches, Machine machine);
    static Target bits16(Model model = Model::Small);
    static Target bits32();

    // (Visual C++ 2.0 takes no notice of /vd0)
    bool has_displacements() const { return !without_displacements || version < 1000; }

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
