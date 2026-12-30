// LIB /DEF: the import library of a DLL and the .exp file the DLL itself is linked with.
#pragma once

#include <string>
#include <vector>

#include "build/front/dll_definitions.hpp"

namespace cb::build::front {

// What an object file has to do with it.
struct ObjectNames {
    std::string file;
    std::vector<std::string> defined;       // for others
    std::string for_linker;                 // its .drectve
};

struct DllLibraryRequest {
    std::string definitions;                // the .def file's name; may be empty
    std::string name;                       // the DLL's, where the definitions have none
    std::string library;                    // the file to be made, for the messages
    std::vector<std::string> exports;       // the values of /EXPORT
    std::vector<std::string> wanted;        // ... of /INCLUDE: symbols that must be there
    std::vector<ObjectNames> objects, libraries;
};

// Finds the symbols the definitions mean (`std8` is _std8@8 in the object), puts in the objects' own exports, and numbers all of them. Without
// objects, all are functions of C.
void complete(DllDefinitions& definitions, const DllLibraryRequest& request);

}  // namespace cb::build::front
