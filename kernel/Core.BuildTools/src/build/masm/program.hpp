// What a source says: types, names, segments and the places in them the linker fills in.
#pragma once

#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace cb::build::own_masm {

enum class Distance : std::uint8_t { None, Near16, Far16, Near32, Far32 };
inline bool is_far(Distance d) { return d == Distance::Far16 || d == Distance::Far32; }
inline bool is_near(Distance d) { return d == Distance::Near16 || d == Distance::Near32; }
inline bool is_wide(Distance d) { return d == Distance::Near32 || d == Distance::Far32; }

enum class Convention : std::uint8_t { None, C, SysCall, StdCall, Pascal, Fortran, Basic };

struct Type;

// How a procedure is called.
struct Prototype {
    Distance distance = Distance::None;
    Convention convention = Convention::None;
    struct Parameter {
        const Type* type = nullptr;         // null: VARARG
        std::string name;
    };
    std::vector<Parameter> parameters;
};

struct Field {
    std::string name;                       // may be empty
    const Type* type = nullptr;
    std::uint32_t offset = 0, count = 1;
    std::uint32_t size = 0;                 // of all
    std::string start;                      // what stood behind its type: its value when none is given
    bool is_group = false;                  // a structure written within this one without a name: its fields are this one's, too
    unsigned shift = 0, width = 0;          // of a record
};

struct Type {
    enum class Kind : std::uint8_t { Number, Signed, Real, Pointer, Code, Structure, Union, Record, Procedure };
    Kind kind = Kind::Number;
    std::string name;
    std::uint32_t size = 0;
    std::uint32_t alignment = 1;            // of a structure
    const Type* target = nullptr;           // of a pointer; null: to anything
    Distance distance = Distance::None;     // Code; and a pointer's
    std::vector<Field> fields{};
    Prototype prototype{};                    // Procedure
    std::string original{};                 // the type a name of TYPEDEF stands for

    bool is_structure() const { return kind == Kind::Structure || kind == Kind::Union; }
};

struct Group;
struct Symbol;

struct Fixup {
    enum class Kind : std::uint8_t { Low8, High8, Offset16, Segment, Far16, Offset32, Far32 };
    std::uint32_t at = 0;
    Kind kind = Kind::Offset16;
    bool is_relative = false;               // counted from behind the place
    // One of the three is what it leads to; the frame is a group, a segment, or (neither) the target's own.
    const Symbol* external = nullptr;
    const struct Segment* segment = nullptr;
    bool is_to_segment = false;             // to the segment as such, not to a place in it
    const Group* group = nullptr;
    const Group* frame_group = nullptr;
    const struct Segment* frame_segment = nullptr;
    std::uint32_t plus = 0;
    std::uint32_t origin = 0;               // how much of that is the place of a name: MASM writes it apart from what is added to it

    std::uint32_t width() const {
        switch (kind) {
        case Kind::Low8: case Kind::High8: return 1;
        case Kind::Offset16: case Kind::Segment: return 2;
        case Kind::Far16: case Kind::Offset32: return 4;
        default: return 6;
        }
    }
};

struct Segment {
    enum class Combine : std::uint8_t { Private = 0, Public = 2, Stack = 5, Common = 6 };
    std::string name, class_name;
    unsigned alignment = 4;                 // a power: 0 is a byte, 4 a paragraph
    Combine combine = Combine::Private;
    bool is_32 = false, is_absolute = false, is_read_only = false, is_flat = false;
    std::uint32_t frame = 0;                // of an absolute one
    Group* group = nullptr;
    int number = 0;                         // from 1, in the order they are named

    std::uint32_t at = 0, size = 0;
    std::vector<std::uint8_t> bytes;
    std::vector<bool> is_written;           // for each byte: a value was given (not `?`)
    std::vector<bool> is_instruction;       // ... and it was one of an instruction
    bool is_written_twice = false;          // ORG went back over bytes that had a value
    std::vector<Fixup> fixups;
    struct Line {
        std::uint32_t at, line;
        const std::string* file = nullptr;
    };
    std::vector<Line> lines;
    std::uint32_t line_seen = 0;
};

struct Group {
    std::string name;
    std::vector<Segment*> segments;
    bool is_flat = false;
    int number = 0;                         // from 1
    int segments_before = 0;                // how many segments were named before it
};

struct Macro {
    struct Parameter {
        std::string name, usual;
        bool is_required = false, takes_rest = false;
    };
    std::vector<Parameter> parameters;
    std::vector<std::string> locals;
    std::vector<std::string> first_lines;   // LOCAL and what stands before it, as in the source
    std::vector<std::string> lines;
    bool is_function = false;               // it has EXITM with a value
};

struct Symbol {
    enum class Kind : std::uint8_t { None, Number, Label, External, Common, Segment, Group, Text, Macro, Type, Local };
    std::string name;
    std::uint32_t order = 0;                // the how-manieth name of the source it is
    enum class Spelling : std::uint8_t { Seen, Public, Procedure, Declared } spelling = Spelling::Seen;     // who says how others read it: the last of these does
    Kind kind = Kind::None;
    int pass = 0;                           // the pass that defined it last
    bool is_private = false;                // PROC PRIVATE
    bool is_public = false, is_changeable = false, is_changed = false, is_procedure = false, is_used = false, is_export = false;
    bool is_difference = false;             // a number that is the distance of two places
    bool is_soft = false;                   // EXTERNDEF, PROTO: an external name only when it is used and not defined
    std::int64_t value = 0;                 // a number; the offset of a label; of a local variable from BP
    Segment* segment = nullptr;
    Group* group = nullptr;
    const Type* type = nullptr;
    std::uint32_t count = 1, first_count = 1;       // LENGTHOF, and LENGTH, which knows only the first repetition
    Convention convention = Convention::None;
    std::string text;                       // Text
    std::shared_ptr<const Macro> macro;
    std::shared_ptr<const Type> prototype;  // of a procedure
    int prototype_pass = 0;                 // when it was last said
    std::uint32_t parameter_bytes = 0, size = 0;    // of a procedure
    std::uint32_t first_instruction = 0;    // ... behind what saves registers and makes room
    bool is_far_common = false;
    std::string second;                     // EXTERN a (b): the name taken when nobody has it
    int number = 0;                         // among the external names, from 1
};

}  // namespace cb::build::own_masm
