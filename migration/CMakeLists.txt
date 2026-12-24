# The migrated components' build (migration/Build.cmake), in a folder scope of its own: the old tree's flags, not the
# compile options the rules set for the system's own components (cmake/CbBuildSettings.cmake), and its own output folder
# (build/<name>/Migrated/bin), the path every tool uses: the program (shells/CodeBreaker) goes there too.
set_property(DIRECTORY PROPERTY COMPILE_OPTIONS "")
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/Migrated/bin")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/Migrated/bin")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/Migrated/lib")
include("${CMAKE_CURRENT_LIST_DIR}/Build.cmake")
