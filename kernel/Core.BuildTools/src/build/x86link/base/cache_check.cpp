// build/x86link/base/cache_check.cpp -- see cache_check.hpp.
#include "build/x86link/base/cache_check.hpp"

#include <cstddef>

#include "build/x86link/link/linkstd.h"   // (the others need it first)
#include "build/x86link/link/link.hpp"
#include "build/x86link/link/run_state.hpp"
#include "build/x86link/base/alloc.h"
#include "build/x86link/base/fileio.h"
#include "build/x86link/base/objcache.h"

namespace cb_wlink {

bool page_table_outlives_pass1(std::string library_path) {
    Link& link = RunState::begin_run();
    infilelist library{};
    library.name.u.ptr = library_path.data();
    library.handle = NIL_FHANDLE;
    library.status = INSTAT_LIBRARY;
    file_list file{};
    file.infile = &library;

    // Pieces of a block lie one behind the other: opening the library must take none.
    const auto piece = [&] { return static_cast<const char*>(Pass1Alloc(link, sizeof(void*))); };
    const char* const first = piece();
    const std::ptrdiff_t step = piece() - first;
    const bool is_open = CacheOpen(link, &file) && (library.status & INSTAT_PAGE_CACHE) != 0;
    const bool is_apart = piece() - first == 2 * step;
    if (is_apart) {
        ReleasePass1Blocks();
        CacheClose(link, &file, 3);
        CacheClose(link, &file, 3);
    }
    RunState::end_run();
    return is_open && is_apart;
}

}  // namespace cb_wlink
