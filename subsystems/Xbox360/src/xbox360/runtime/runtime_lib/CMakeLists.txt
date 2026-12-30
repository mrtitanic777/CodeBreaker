# The Xbox 360 runtime as a DLL, one for every title: Xbox360.dll, its import library Xbox360.lib and imports.txt (the imports it
# implements), in <dir>. A download has them ready-made (prebuilt/<march>/, tools/Scripts/src/package_release.cmd); in a checkout
# x360.cmake builds them in X360_BUILD_ROOT/runtime-<key> (key = the compiler, -march and the folders). A title's program is its
# recompiled code, its import stubs, title_start.cpp and this DLL beside it.
#
#   cmake -S runtime_lib -B <dir> -G Ninja -DCMAKE_BUILD_TYPE=Release -DX360_CODEBREAKER=<CodeBreaker> -DX360_MARCH=haswell
#         -DCMAKE_CXX_COMPILER=<clang-cl> -DCMAKE_C_COMPILER=<clang-cl>
#   cmake --build <dir> --target x360_runtime
cmake_minimum_required(VERSION 3.20)
project(x360_runtime CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY MultiThreadedDLL)   # the titles' too, whatever their build type (x360.cmake): mods.h passes strings
if (NOT X360_CODEBREAKER OR NOT EXISTS "${X360_CODEBREAKER}/thirdparty/Bundled/simde")
    message(FATAL_ERROR "X360_CODEBREAKER must name CodeBreaker's folder (it is \"${X360_CODEBREAKER}\").")
endif()
set(X360_MARCH "haswell" CACHE STRING "-march of the build")

get_filename_component(X360_ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
set(X360_RUNTIME "${X360_ROOT}")
set(X360_PPC_SHARED "${X360_RUNTIME}/ppc_shared")
# SIMDe, the headers ppc_context.h (ppc_shared) is written on
set(X360_SIMDE "${X360_CODEBREAKER}/thirdparty/Bundled/simde")
# the system UI, LIVE client, package, controller and transition libraries
set(X360_LIBRARIES "${X360_ROOT}/system")

file(GLOB_RECURSE runtime_sources CONFIGURE_DEPENDS "${X360_RUNTIME}/src/*.cpp")
# The platform layer (src/platform/platform.h): one host's implementation is built, Windows's in src/platform/win32/.
if (NOT WIN32)
    list(FILTER runtime_sources EXCLUDE REGEX "/src/platform/win32/")
endif()
include("${X360_LIBRARIES}/xui/xui.cmake")
include("${X360_LIBRARIES}/live/live.cmake")
include("${X360_LIBRARIES}/stfs/stfs.cmake")
include("${X360_LIBRARIES}/guide/guide.cmake")
include("${X360_LIBRARIES}/transition/transition.cmake")
include("${X360_LIBRARIES}/pads/pads.cmake")
# (no XEX reader: the runtime loads the module images CodeBreaker writes, src/xex.cpp)
# the console's export names by ordinal (kernel::OrdinalName), from CodeBreaker's knowledge base
set(ordinal_names "${CMAKE_CURRENT_BINARY_DIR}/ordinal_names.cpp")
set(ordinal_json "${X360_CODEBREAKER}/config/knowledge/xbox360/ordinals.json")
add_custom_command(OUTPUT "${ordinal_names}"
    COMMAND "${CMAKE_COMMAND}" "-DSOURCE=${ordinal_json}" "-DOUT=${ordinal_names}" -P "${X360_ROOT}/tools/gen_ordinal_names.cmake"
    DEPENDS "${X360_ROOT}/tools/gen_ordinal_names.cmake" "${ordinal_json}"
    COMMENT "The console's export names by ordinal")
list(FILTER runtime_sources EXCLUDE REGEX "/src/title_start\\.cpp$")   # (the title's)
add_library(x360_runtime SHARED ${runtime_sources} "${ordinal_names}" ${X360_XUI_SOURCES} ${X360_LIVE_SOURCES} ${X360_STFS_SOURCES}
    ${X360_GUIDE_SOURCES} ${X360_TRANSITION_SOURCES} ${X360_PADS_SOURCES})
target_include_directories(x360_runtime PRIVATE "${X360_RUNTIME}/src" "${X360_PPC_SHARED}"
    "${X360_SIMDE}" "${X360_XUI_INCLUDE_DIR}" ${X360_LIVE_INCLUDE_DIRS}
    "${X360_STFS_INCLUDE_DIR}" "${X360_GUIDE_INCLUDE_DIR}" "${X360_TRANSITION_INCLUDE_DIR}" "${X360_PADS_INCLUDE_DIR}")
target_compile_options(x360_runtime PRIVATE -fno-strict-aliasing -march=${X360_MARCH} /fp:strict /Z7)
target_compile_definitions(x360_runtime PRIVATE X360_RUNTIME_BUILD NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
target_link_libraries(x360_runtime PRIVATE winmm xinput bcrypt d3d12 dxgi d3dcompiler ole32 ws2_32)
target_link_options(x360_runtime PRIVATE /DEBUG /PDBALTPATH:%_PDB% /OPT:REF /OPT:ICF)   # (no path of the building computer in the DLL)
set_target_properties(x360_runtime PROPERTIES OUTPUT_NAME Xbox360 RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}" ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
add_custom_command(TARGET x360_runtime POST_BUILD
    COMMAND "${CMAKE_COMMAND}" "-DKERNEL_DIR=${X360_RUNTIME}/src/kernel" "-DOUT=${CMAKE_BINARY_DIR}/imports.txt" -P "${X360_ROOT}/tools/list_imports.cmake")
