// decompile/windows_records.hpp -- the structures a program of Windows hands to the system, by what the system's functions are declared to take.
//
//     windows_records::pointed_to("LPCRECT")     RECT: 16 bytes, left at 0, top at 4, right at 8, bottom at 12
//     windows_records::given("GetObjectA", ...)  BITMAP or LOGFONTA, by the size the call gives
//
// A frame has no types: a RECT on the stack comes from the engine as four variables, of which only the first is seen to be handed over, and the
// writes of the others look like writes nobody reads. The layouts are the 32-bit headers' of Windows 95 and NT 4.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace cb::decompile::windows_records {

struct Field {
    std::string name;
    std::uint32_t offset = 0;
    std::uint32_t size = 0;   // 1, 2 or 4
};
struct Record {
    std::string name;
    std::uint32_t size = 0;
    std::vector<Field> fields;   // (an array's bytes are in none)
    const Field* at(std::uint32_t offset, std::uint32_t bytes) const;
};

const Record* named(std::string_view name);
// The structure a parameter of this type points to ("LPRECT", "const RECT *", "struct tagRECT *"); null: none that is known.
const Record* pointed_to(std::string_view type);
// The structure at argument `index` of a call, declared to take `type`. Where the function takes several, or any, `number(i)` -- the value of
// argument i when it is a number -- says which.
const Record* given(std::string_view function, std::size_t index, std::string_view type,
                    const std::function<std::optional<std::int64_t>(std::size_t)>& number);

}  // namespace cb::decompile::windows_records
