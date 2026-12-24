# The Xbox 360 runtime as one static library, built once for every title compiled with the same register settings
# (x360.cmake: x360_title configures and builds it in X360_BUILD_ROOT/runtime-<key>, key = the settings, the
# compiler, -march and CodeBreaker's folder). A title's program is then its recompiled code, its import stubs and this library.
#
#   cmake -S runtime_lib -B <dir> -G Ninja -DCMAKE_BUILD_TYPE=Release -DX360_SETTINGS_DIR=<dir>
#         -DX360_CODEBREAKER=<CodeBreaker> -DX360_MARCH=haswell -DCMAKE_CXX_COMPILER=<clang-cl> -DCMAKE_C_COMPILER=<clang-cl>
#   cmake --build <dir> --target x360_runtime
#
# X360_SETTINGS_DIR holds x360_ppc_settings.h: the PPCContext layout the runtime is compiled for.
cmake_minimum_required(VERSION 3.20)
project(x360_runtime CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if (NOT X360_SETTINGS_DIR)
    message(FATAL_ERROR "X360_SETTINGS_DIR is required (the folder holding x360_ppc_settings.h)")
endif()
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
add_library(x360_runtime STATIC ${runtime_sources} "${ordinal_names}" ${X360_XUI_SOURCES} ${X360_LIVE_SOURCES} ${X360_STFS_SOURCES}
    ${X360_GUIDE_SOURCES} ${X360_TRANSITION_SOURCES} ${X360_PADS_SOURCES})
target_include_directories(x360_runtime PRIVATE "${X360_RUNTIME}/src" "${X360_PPC_SHARED}" "${X360_SETTINGS_DIR}"
    "${X360_SIMDE}" "${X360_XUI_INCLUDE_DIR}" ${X360_LIVE_INCLUDE_DIRS}
    "${X360_STFS_INCLUDE_DIR}" "${X360_GUIDE_INCLUDE_DIR}" "${X360_TRANSITION_INCLUDE_DIR}" "${X360_PADS_INCLUDE_DIR}")
target_compile_options(x360_runtime PRIVATE -fno-strict-aliasing -march=${X360_MARCH} /fp:strict /Z7)
target_compile_definitions(x360_runtime PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
