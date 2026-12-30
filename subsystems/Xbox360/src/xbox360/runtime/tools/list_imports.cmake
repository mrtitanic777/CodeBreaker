# The kernel/XAM imports the runtime implements, one a line: the GUEST_IMPORT(Name) definitions in its kernel sources. The list goes
# beside the runtime's DLL, so that a title's build needs none of these sources (gen_import_stubs.cmake).
#
#   cmake -DKERNEL_DIR=<runtime kernel source dir> -DOUT=<imports.txt> -P list_imports.cmake
cmake_minimum_required(VERSION 3.20)
file(GLOB_RECURSE kernel_sources "${KERNEL_DIR}/*.cpp")
set(implemented "")
foreach (source IN LISTS kernel_sources)
    get_filename_component(source_name "${source}" NAME)
    if (source_name STREQUAL "imports_unimplemented.cpp")
        continue()
    endif()
    file(READ "${source}" text)
    string(REGEX MATCHALL "\n[ \t]*GUEST_IMPORT\\([A-Za-z0-9_]+\\)" found "\n${text}")
    foreach (line IN LISTS found)
        string(REGEX REPLACE "^.*GUEST_IMPORT\\(([A-Za-z0-9_]+)\\)$" "\\1" name "${line}")
        list(APPEND implemented "${name}")
    endforeach()
endforeach()
list(REMOVE_DUPLICATES implemented)
list(SORT implemented)
list(JOIN implemented "\n" text)
file(WRITE "${OUT}" "${text}\n")
