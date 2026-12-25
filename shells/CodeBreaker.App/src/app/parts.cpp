// app/parts.cpp -- see app/parts.hpp. parts_found.inc is made by the build (cmake/Parts.cmake): CB_PART(Java), CB_PART(Xna), ...
#include "app/parts.hpp"

namespace cb::parts {
#define CB_PART(name) extern const Part name;
#include "parts_found.inc"
#undef CB_PART
}  // namespace cb::parts

namespace cb::app {

namespace {
constexpr const cb::parts::Part* kParts[] = {
#define CB_PART(name) &cb::parts::name,
#include "parts_found.inc"
#undef CB_PART
};
}  // namespace

std::span<const cb::parts::Part* const> parts() { return kParts; }

}  // namespace cb::app
