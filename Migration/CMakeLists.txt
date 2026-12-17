# The migrated components' build (Migration/Build.cmake), in a folder scope of its own: the old tree's flags, not the
# compile options the rules set for the system's own components (CMake/CbBuildSettings.cmake).
set_property(DIRECTORY PROPERTY COMPILE_OPTIONS "")
include("${CMAKE_CURRENT_LIST_DIR}/Build.cmake")
