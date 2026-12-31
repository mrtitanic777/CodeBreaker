// core/dos_name.hpp -- a file name written as DOS and Windows write them, given to this system. OpenWatcom's linker (build/x86link)
// names every file so; the header includes <string> alone, because its sources include it.
#pragma once

#include <string>

namespace cb::fs {

// `name` as this system opens it. On Windows: as it is. Elsewhere '\' separates folders like '/', and a part that is not there as written is the
// one there that differs in case only ("LIB286\WIN\Windows.lib" is lib286/win/windows.lib); a part nothing matches stays as it is written.
std::string dos_name(std::string name);

}  // namespace cb::fs
