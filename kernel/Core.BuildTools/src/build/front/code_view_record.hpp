// The records of CodeView 4: their kinds, and how one is put together. Only for code_view*.cpp.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

#include "build/front/code_view.hpp"

namespace cb::build::front {

// The kinds of types.
enum CodeViewLeaf : unsigned {
    kModifier = 0x0001, kPointer = 0x0002, kArray = 0x0003, kClass = 0x0004, kStructure = 0x0005, kUnion = 0x0006, kEnumeration = 0x0007, kProcedure = 0x0008, kMemberFunction = 0x0009, kTableShape = 0x000A,
    kArguments = 0x0201, kFields = 0x0204, kBits = 0x0206, kMethodList = 0x0207, kBase = 0x0400, kVirtualBase = 0x0401, kFurtherVirtualBase = 0x0402, kEnumerator = 0x0403,
    kMoreFields = 0x0404, kMember = 0x0406, kStaticMember = 0x0407, kMethod = 0x0408, kNestedType = 0x0409, kFunctionTable = 0x040A,
};

inline constexpr unsigned kNoType = 0x0000, kSegmentType = 0x0002, kVoid = 0x0003, kShort = 0x0011;
inline constexpr unsigned kConstPointer = 0x400;                   // beside its mode: `this`
inline constexpr unsigned kFirstOwn = 0x1000, kFirstPointer = 0x0100;     // numbers below have a meaning of their own
inline constexpr unsigned kNear16 = 0, kFar16 = 1, kHuge16 = 2, kOfSegment = 3, kOfValue = 4, kOfSegmentOfValue = 5, kOfType = 8, kOfSelf = 9, kNear32 = 10;
inline constexpr unsigned kReferenceMode = 1, kMemberMode = 2, kMemberFunctionMode = 3;
inline constexpr unsigned kNotDefined = 0x80, kIsInside = 0x08, kHasConstructor = 0x02, kHasOperators = 0x04;      // of a structure
inline constexpr std::size_t kPlaceOfSegment = 6;                         // in a pointer based on one, from its kind on

inline bool has_name(const Declaration& d) { return d.name != nullptr && !d.name->empty(); }
// (the compiler's own variables have a mark in front that no name of a program has)
inline bool is_written(const Declaration& d) { return has_name(d) && !d.name->starts_with('$') && !d.name->starts_with('?') && !d.name->starts_with("_$S"); }


class CodeView::Record {
public:
    explicit Record(unsigned kind) { word(kind); }
    Record& byte(unsigned v) {
        bytes.push_back(static_cast<std::uint8_t>(v & 0xFF));
        return *this;
    }
    Record& word(unsigned v) { return byte(v).byte(v >> 8); }
    Record& dword(std::uint32_t v) { return word(v & 0xFFFF).word(v >> 16); }
    // An offset or a length in the code.
    Record& offset(std::uint32_t v, bool is_16) { return is_16 ? word(v) : dword(v); }
    // One that may be of any size.
    Record& number(std::uint32_t v) {
        constexpr unsigned kIsWord = 0x8002, kIsLong = 0x8004;
        if (v < 0x8000) return word(v);
        return v < 0x10000 ? word(kIsWord).word(v) : word(kIsLong).dword(v);
    }
    Record& signed_number(std::int64_t v) {
        constexpr unsigned kIsByte = 0x8000, kIsShort = 0x8001, kIsSigned = 0x8003;
        if (v >= 0) return number(static_cast<std::uint32_t>(v));
        if (v >= -0x80) return word(kIsByte).byte(static_cast<unsigned>(v & 0xFF));
        return v >= -0x8000 ? word(kIsShort).word(static_cast<unsigned>(v & 0xFFFF)) : word(kIsSigned).dword(static_cast<std::uint32_t>(v & 0xFFFFFFFF));
    }
    Record& name(std::string_view n) {
        n = n.substr(0, 255);
        byte(static_cast<unsigned>(n.size()));
        bytes.insert(bytes.end(), n.begin(), n.end());
        return *this;
    }
    // Up to a place in fours, by bytes that say how many are left. `before`: the bytes ahead of the record.
    Record& fill_up(std::size_t before) {
        for (std::size_t left = (4 - (bytes.size() + before) % 4) % 4; left != 0; --left) byte(0xF0 + static_cast<unsigned>(left));
        return *this;
    }
    std::vector<std::uint8_t> bytes;
};

}  // namespace cb::build::front
