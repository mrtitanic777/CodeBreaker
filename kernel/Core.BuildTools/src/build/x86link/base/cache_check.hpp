// build/x86link/base/cache_check.hpp -- what a test asks of the file cache (mixcache.cpp) that no link shows for certain. CodeBreaker's own.
#pragma once

#include <string>

namespace cb_wlink {

// Whether a library's table of pages lies outside the blocks of pass 1, which are given back before the libraries are read for the last time; the
// library is closed twice after that.
bool page_table_outlives_pass1(std::string library_path);

}  // namespace cb_wlink
