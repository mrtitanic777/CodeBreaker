// cl's /Fs in 16 bits: the source with numbers before its lines and what the compiler said behind them, the variables of each function, and all names.
#pragma once

#include <cstdint>
#include <ctime>
#include <string>
#include <string_view>
#include <vector>

#include "build/front/listing_notes.hpp"
#include "build/front/object_file.hpp"

namespace cb::build::front {

struct SourceListing {
    struct Said {
        std::uint32_t line = 0;         // of the source; 0: of another file
        std::string text;
    };
    std::string_view text;              // the source
    std::vector<Said> said;             // in the order it was said
    std::size_t errors = 0;
    std::tm when = {};
    // What was made; null when the source has errors.
    const ObjectFile* object = nullptr;
    const ListingNotes* notes = nullptr;
};

std::string source_listing(const SourceListing& listing);

}  // namespace cb::build::front
