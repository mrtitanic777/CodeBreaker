# cmake/Build.cmake: builds the components moved from the first repository's src/ (docs/history.md) as that tree did:
# the same targets, flags, unity batches and engines. A component leaves it when it meets every rule (RULES.md).
get_filename_component(CB_REPO "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
set(CB_ROOT "${CB_REPO}/cmake")
set(CB_AREA_ROOTS
  ${CB_REPO}/kernel/Runtime/include
  ${CB_REPO}/kernel/Core.Base/include
  ${CB_REPO}/kernel/Core.Cache/include
  ${CB_REPO}/kernel/Core.BuildTools/include
  ${CB_REPO}/kernel/Core.Assembler/include
  ${CB_REPO}/kernel/Core.KnowledgeBase/include
  ${CB_REPO}/kernel/Core.Database/include
  ${CB_REPO}/kernel/Core.Knowledge/include
  ${CB_REPO}/kernel/Core.Store/include
  ${CB_REPO}/kernel/Core.Jobs/include
  ${CB_REPO}/kernel/Core.Decompiler/include
  ${CB_REPO}/drivers/Formats/include
  ${CB_REPO}/drivers/Formats.Windows/include
  ${CB_REPO}/drivers/Formats.Archives/include
  ${CB_REPO}/drivers/Formats.Xbox/include
  ${CB_REPO}/drivers/Formats.Consoles/include
  ${CB_REPO}/drivers/Formats.Media/include
  ${CB_REPO}/drivers/Formats.Platforms/include
  ${CB_REPO}/subsystems/Toolchain/include
  ${CB_REPO}/subsystems/Build/include
  ${CB_REPO}/subsystems/Symbols/include
  ${CB_REPO}/subsystems/Symbols.Naming/include
  ${CB_REPO}/subsystems/Analysis/include
  ${CB_REPO}/subsystems/Compare/include
  ${CB_REPO}/subsystems/Verify.Coverage/include
  ${CB_REPO}/subsystems/Decompiler/include
  ${CB_REPO}/subsystems/Decompiler.Arm/include
  ${CB_REPO}/subsystems/Decompiler.Mips/include
  ${CB_REPO}/subsystems/Decompiler.PowerPC/include
  ${CB_REPO}/subsystems/Decompiler.Retro/include
  ${CB_REPO}/subsystems/Emulator/include
  ${CB_REPO}/subsystems/Language.L2/include
  ${CB_REPO}/subsystems/Language/include
  ${CB_REPO}/subsystems/Language.Go/include
  ${CB_REPO}/subsystems/Language.Swift/include
  ${CB_REPO}/subsystems/Language.Rust/include
  ${CB_REPO}/subsystems/Language.CSharp/include
  ${CB_REPO}/subsystems/Language.Python/include
  ${CB_REPO}/subsystems/Language.Java/include
  ${CB_REPO}/subsystems/Java/include
  ${CB_REPO}/subsystems/DotNet/include
  ${CB_REPO}/subsystems/DotNet.Client/include
  ${CB_REPO}/subsystems/Xna/include
  ${CB_REPO}/subsystems/Xbox360/include
  ${CB_REPO}/subsystems/Invert/include
  ${CB_REPO}/subsystems/Verify.Exact/include
  ${CB_REPO}/subsystems/Port/include
  ${CB_REPO}/subsystems/Recompile/include
  ${CB_REPO}/subsystems/Verify/include
  ${CB_REPO}/subsystems/Verify.Translate/include
  ${CB_REPO}/subsystems/Source/include
  ${CB_REPO}/subsystems/Engine/include
  ${CB_REPO}/sdk/CodeBreaker.Files/include
  ${CB_REPO}/kernel/Core/include
  ${CB_REPO}/kernel/Platform/include
  ${CB_REPO}/sdk/CodeBreaker.Sdk/include
  ${CB_REPO}/shells/CodeBreaker.App/include
  ${CB_REPO}/kernel/Runtime/src
  ${CB_REPO}/kernel/Core.Base/src
  ${CB_REPO}/kernel/Core.Cache/src
  ${CB_REPO}/kernel/Core.BuildTools/src
  ${CB_REPO}/kernel/Core.Assembler/src
  ${CB_REPO}/kernel/Core.KnowledgeBase/src
  ${CB_REPO}/kernel/Core.Database/src
  ${CB_REPO}/kernel/Core.Knowledge/src
  ${CB_REPO}/kernel/Core.Store/src
  ${CB_REPO}/kernel/Core.Jobs/src
  ${CB_REPO}/kernel/Core.Decompiler/src
  ${CB_REPO}/drivers/Formats/src
  ${CB_REPO}/drivers/Formats.Windows/src
  ${CB_REPO}/drivers/Formats.Archives/src
  ${CB_REPO}/drivers/Formats.Xbox/src
  ${CB_REPO}/drivers/Formats.Consoles/src
  ${CB_REPO}/drivers/Formats.Media/src
  ${CB_REPO}/drivers/Formats.Platforms/src
  ${CB_REPO}/subsystems/Toolchain/src
  ${CB_REPO}/subsystems/Build/src
  ${CB_REPO}/subsystems/Symbols/src
  ${CB_REPO}/subsystems/Symbols.Naming/src
  ${CB_REPO}/subsystems/Analysis/src
  ${CB_REPO}/subsystems/Compare/src
  ${CB_REPO}/subsystems/Verify.Coverage/src
  ${CB_REPO}/subsystems/Decompiler/src
  ${CB_REPO}/subsystems/Decompiler.Arm/src
  ${CB_REPO}/subsystems/Decompiler.Mips/src
  ${CB_REPO}/subsystems/Decompiler.PowerPC/src
  ${CB_REPO}/subsystems/Decompiler.Retro/src
  ${CB_REPO}/subsystems/Emulator/src
  ${CB_REPO}/subsystems/Language.L2/src
  ${CB_REPO}/subsystems/Language/src
  ${CB_REPO}/subsystems/Language.Go/src
  ${CB_REPO}/subsystems/Language.Swift/src
  ${CB_REPO}/subsystems/Language.Rust/src
  ${CB_REPO}/subsystems/Language.CSharp/src
  ${CB_REPO}/subsystems/Language.Python/src
  ${CB_REPO}/subsystems/Language.Java/src
  ${CB_REPO}/subsystems/Java/src
  ${CB_REPO}/subsystems/DotNet/src
  ${CB_REPO}/subsystems/Xna/src
  ${CB_REPO}/subsystems/Xbox360/src
  ${CB_REPO}/subsystems/Invert/src
  ${CB_REPO}/subsystems/Verify.Exact/src
  ${CB_REPO}/subsystems/Port/src
  ${CB_REPO}/subsystems/Recompile/src
  ${CB_REPO}/subsystems/Verify/src
  ${CB_REPO}/subsystems/Verify.Translate/src
  ${CB_REPO}/subsystems/Source/src
  ${CB_REPO}/subsystems/Engine/src
  ${CB_REPO}/sdk/CodeBreaker.Sdk/src
  ${CB_REPO}/shells/CodeBreaker.App/src
)
# Each area's code and tests: <Component>/src and /tests (src/<area> with two areas)
set(CB_SRC_core "${CB_REPO}/kernel/Runtime/src")
set(CB_TESTS_core "${CB_REPO}/kernel/Runtime/tests")
set(CB_ONE_AREA_Runtime "core")
set(CB_SRC_base "${CB_REPO}/kernel/Core.Base/src")
set(CB_TESTS_base "${CB_REPO}/kernel/Core.Base/tests")
set(CB_ONE_AREA_Core.Base "base")
set(CB_SRC_cache "${CB_REPO}/kernel/Core.Cache/src")
set(CB_SRC_build_tools "${CB_REPO}/kernel/Core.BuildTools/src")
set(CB_TESTS_build_tools "${CB_REPO}/kernel/Core.BuildTools/tests")
set(CB_ONE_AREA_Core.BuildTools "build_tools")
set(CB_SRC_assembler "${CB_REPO}/kernel/Core.Assembler/src")
set(CB_TESTS_assembler "${CB_REPO}/kernel/Core.Assembler/tests")
set(CB_ONE_AREA_Core.Assembler "assembler")
set(CB_SRC_knowledge_base "${CB_REPO}/kernel/Core.KnowledgeBase/src")
set(CB_TESTS_cache "${CB_REPO}/kernel/Core.Cache/tests")
set(CB_TESTS_knowledge_base "${CB_REPO}/kernel/Core.KnowledgeBase/tests")
set(CB_ONE_AREA_Core.Cache "cache")
set(CB_ONE_AREA_Core.KnowledgeBase "knowledge_base")
set(CB_SRC_database "${CB_REPO}/kernel/Core.Database/src")
set(CB_TESTS_database "${CB_REPO}/kernel/Core.Database/tests")
set(CB_ONE_AREA_Core.Database "database")
set(CB_SRC_knowledge "${CB_REPO}/kernel/Core.Knowledge/src")
set(CB_TESTS_knowledge "${CB_REPO}/kernel/Core.Knowledge/tests")
set(CB_ONE_AREA_Core.Knowledge "knowledge")
set(CB_SRC_store "${CB_REPO}/kernel/Core.Store/src")
set(CB_TESTS_store "${CB_REPO}/kernel/Core.Store/tests")
set(CB_ONE_AREA_Core.Store "store")
set(CB_SRC_jobs "${CB_REPO}/kernel/Core.Jobs/src")
set(CB_TESTS_jobs "${CB_REPO}/kernel/Core.Jobs/tests")
set(CB_ONE_AREA_Core.Jobs "jobs")
set(CB_SRC_formats "${CB_REPO}/drivers/Formats/src" "${CB_REPO}/drivers/Formats.Windows/src" "${CB_REPO}/drivers/Formats.Archives/src" "${CB_REPO}/drivers/Formats.Xbox/src" "${CB_REPO}/drivers/Formats.Consoles/src" "${CB_REPO}/drivers/Formats.Media/src")   # (the engine, then a driver folder per family)
set(CB_TESTS_formats "${CB_REPO}/drivers/Formats/tests" "${CB_REPO}/drivers/Formats.Windows/tests" "${CB_REPO}/drivers/Formats.Archives/tests" "${CB_REPO}/drivers/Formats.Xbox/tests" "${CB_REPO}/drivers/Formats.Consoles/tests" "${CB_REPO}/drivers/Formats.Media/tests")
set(CB_ONE_AREA_Formats "formats")
set(CB_ONE_AREA_Formats.Windows "formats")
set(CB_ONE_AREA_Formats.Archives "formats")
set(CB_ONE_AREA_Formats.Xbox "formats")
set(CB_ONE_AREA_Formats.Consoles "formats")
set(CB_ONE_AREA_Formats.Media "formats")
set(CB_SRC_platforms "${CB_REPO}/drivers/Formats.Platforms/src")
set(CB_TESTS_platforms "${CB_REPO}/drivers/Formats.Platforms/tests")
set(CB_ONE_AREA_Formats.Platforms "platforms")
set(CB_SRC_toolchain "${CB_REPO}/subsystems/Toolchain/src")
set(CB_TESTS_toolchain "${CB_REPO}/subsystems/Toolchain/tests")
set(CB_ONE_AREA_Toolchain "toolchain")
set(CB_SRC_build "${CB_REPO}/subsystems/Build/src")
set(CB_TESTS_build "${CB_REPO}/subsystems/Build/tests")
set(CB_ONE_AREA_Build "build")
set(CB_SRC_symbols "${CB_REPO}/subsystems/Symbols/src")
set(CB_TESTS_symbols "${CB_REPO}/subsystems/Symbols/tests")
set(CB_ONE_AREA_Symbols "symbols")
set(CB_SRC_naming "${CB_REPO}/subsystems/Symbols.Naming/src")
set(CB_TESTS_naming "${CB_REPO}/subsystems/Symbols.Naming/tests")
set(CB_ONE_AREA_Symbols.Naming "naming")
set(CB_SRC_analyze "${CB_REPO}/subsystems/Analysis/src")
set(CB_TESTS_analyze "${CB_REPO}/subsystems/Analysis/tests")
set(CB_ONE_AREA_Analysis "analyze")
set(CB_SRC_compare "${CB_REPO}/subsystems/Compare/src")
set(CB_TESTS_compare "${CB_REPO}/subsystems/Compare/tests")
set(CB_ONE_AREA_Compare "compare")
set(CB_SRC_coverage "${CB_REPO}/subsystems/Verify.Coverage/src")
set(CB_TESTS_coverage "${CB_REPO}/subsystems/Verify.Coverage/tests")
set(CB_ONE_AREA_Verify.Coverage "coverage")
set(CB_SRC_decompile "${CB_REPO}/subsystems/Decompiler/src" "${CB_REPO}/subsystems/Decompiler.Arm/src" "${CB_REPO}/subsystems/Decompiler.Mips/src" "${CB_REPO}/subsystems/Decompiler.PowerPC/src" "${CB_REPO}/subsystems/Decompiler.Retro/src")   # (and its driver folders)
set(CB_TESTS_decompile "${CB_REPO}/kernel/Core.Decompiler/tests" "${CB_REPO}/subsystems/Decompiler/tests" "${CB_REPO}/subsystems/Decompiler.Arm/tests" "${CB_REPO}/subsystems/Decompiler.Mips/tests" "${CB_REPO}/subsystems/Decompiler.PowerPC/tests" "${CB_REPO}/subsystems/Decompiler.Retro/tests")
set(CB_ONE_AREA_Decompiler "decompile")
set(CB_ONE_AREA_Decompiler.Arm "decompile")
set(CB_ONE_AREA_Decompiler.Mips "decompile")
set(CB_ONE_AREA_Decompiler.PowerPC "decompile")
set(CB_ONE_AREA_Decompiler.Retro "decompile")
set(CB_SRC_emulate "${CB_REPO}/subsystems/Emulator/src")
set(CB_TESTS_emulate "${CB_REPO}/subsystems/Emulator/tests")
set(CB_ONE_AREA_Emulator "emulate")
set(CB_SRC_l2 "${CB_REPO}/subsystems/Language.L2/src")
set(CB_TESTS_l2 "${CB_REPO}/subsystems/Language.L2/tests")
set(CB_ONE_AREA_Language.L2 "l2")
set(CB_SRC_translate "${CB_REPO}/subsystems/Language/src" "${CB_REPO}/subsystems/Language.Go/src" "${CB_REPO}/subsystems/Language.Rust/src" "${CB_REPO}/subsystems/Language.CSharp/src" "${CB_REPO}/subsystems/Language.Python/src" "${CB_REPO}/subsystems/Language.Java/src" "${CB_REPO}/subsystems/Language.Swift/src")   # (and its driver folders)
set(CB_TESTS_translate "${CB_REPO}/subsystems/Language/tests" "${CB_REPO}/subsystems/Language.Go/tests" "${CB_REPO}/subsystems/Language.Rust/tests" "${CB_REPO}/subsystems/Language.CSharp/tests" "${CB_REPO}/subsystems/Language.Python/tests" "${CB_REPO}/subsystems/Language.Java/tests" "${CB_REPO}/subsystems/Language.Swift/tests")
set(CB_ONE_AREA_Language "translate")
set(CB_ONE_AREA_Language.Go "translate")
set(CB_ONE_AREA_Language.Swift "translate")
set(CB_ONE_AREA_Language.Rust "translate")
set(CB_ONE_AREA_Language.CSharp "translate")
set(CB_ONE_AREA_Language.Python "translate")
set(CB_ONE_AREA_Language.Java "translate")
set(CB_SRC_java "${CB_REPO}/subsystems/Java/src")
set(CB_TESTS_java "${CB_REPO}/subsystems/Java/tests")
set(CB_ONE_AREA_Java "java")
set(CB_SRC_dotnet "${CB_REPO}/subsystems/DotNet/src")
set(CB_TESTS_dotnet "${CB_REPO}/subsystems/DotNet/tests")
set(CB_ONE_AREA_DotNet "dotnet")
set(CB_SRC_dotnet_client "${CB_REPO}/subsystems/DotNet.Client/src")
set(CB_TESTS_dotnet_client "${CB_REPO}/subsystems/DotNet.Client/tests")
set(CB_ONE_AREA_DotNet.Client "dotnet_client")
set(CB_SRC_xna "${CB_REPO}/subsystems/Xna/src")
set(CB_TESTS_xna "${CB_REPO}/subsystems/Xna/tests")
set(CB_ONE_AREA_Xna "xna")
set(CB_SRC_xbox360 "${CB_REPO}/subsystems/Xbox360/src")
set(CB_TESTS_xbox360 "${CB_REPO}/subsystems/Xbox360/tests")
set(CB_ONE_AREA_Xbox360 "xbox360")
set(CB_SRC_invert "${CB_REPO}/subsystems/Invert/src")
set(CB_TESTS_invert "${CB_REPO}/subsystems/Invert/tests")
set(CB_ONE_AREA_Invert "invert")
set(CB_SRC_exact "${CB_REPO}/subsystems/Verify.Exact/src")
set(CB_TESTS_exact "${CB_REPO}/subsystems/Verify.Exact/tests")
set(CB_ONE_AREA_Verify.Exact "exact")
set(CB_SRC_port "${CB_REPO}/subsystems/Port/src")
set(CB_TESTS_port "${CB_REPO}/subsystems/Port/tests")
set(CB_ONE_AREA_Port "port")
set(CB_SRC_recompile "${CB_REPO}/subsystems/Recompile/src")
set(CB_TESTS_recompile "${CB_REPO}/subsystems/Recompile/tests" "${CB_REPO}/subsystems/Xbox360/tests")
set(CB_ONE_AREA_Recompile "recompile")
set(CB_SRC_verify "${CB_REPO}/subsystems/Verify/src")
set(CB_TESTS_verify "${CB_REPO}/subsystems/Verify/tests")
set(CB_ONE_AREA_Verify "verify")
set(CB_SRC_conform "${CB_REPO}/subsystems/Verify.Translate/src")
set(CB_TESTS_conform "${CB_REPO}/subsystems/Verify.Translate/tests")
set(CB_ONE_AREA_Verify.Translate "conform")
set(CB_SRC_source "${CB_REPO}/subsystems/Source/src")
set(CB_TESTS_source "${CB_REPO}/subsystems/Source/tests")
set(CB_ONE_AREA_Source "source")
set(CB_SRC_engine "${CB_REPO}/subsystems/Engine/src")
set(CB_TESTS_engine "${CB_REPO}/subsystems/Engine/tests")
set(CB_ONE_AREA_Engine "engine")
set(CB_SRC_files "${CB_REPO}/sdk/CodeBreaker.Files/src")
set(CB_TESTS_files "${CB_REPO}/sdk/CodeBreaker.Files/tests")
set(CB_ONE_AREA_CodeBreaker.Files "files")
set(CB_SRC_sdk "${CB_REPO}/sdk/CodeBreaker.Sdk/src")
set(CB_TESTS_sdk "${CB_REPO}/sdk/CodeBreaker.Sdk/tests")
set(CB_ONE_AREA_CodeBreaker.Sdk "sdk")
set(CB_SRC_app "${CB_REPO}/shells/CodeBreaker.App/src/app")
set(CB_TESTS_app "${CB_REPO}/shells/CodeBreaker.App/tests/app")
set(CB_SRC_ui "${CB_REPO}/shells/CodeBreaker.App/src/ui")
set(CB_TESTS_ui "${CB_REPO}/shells/CodeBreaker.App/tests/ui")
set(CB_AREA_analyze "${CB_REPO}/subsystems/Analysis/src")
set(CB_AREA_app "${CB_REPO}/shells/CodeBreaker.App/src")
set(CB_AREA_base "${CB_REPO}/kernel/Core.Base/src")
set(CB_AREA_cache "${CB_REPO}/kernel/Core.Cache/src")
set(CB_AREA_build_tools "${CB_REPO}/kernel/Core.BuildTools/src")
set(CB_AREA_assembler "${CB_REPO}/kernel/Core.Assembler/src")
set(CB_AREA_knowledge_base "${CB_REPO}/kernel/Core.KnowledgeBase/src")
set(CB_AREA_database "${CB_REPO}/kernel/Core.Database/src")
set(CB_AREA_build "${CB_REPO}/subsystems/Build/src")
set(CB_AREA_compare "${CB_REPO}/subsystems/Compare/src")
set(CB_AREA_core "${CB_REPO}/kernel/Runtime/src")
set(CB_AREA_coverage "${CB_REPO}/subsystems/Verify.Coverage/src")
set(CB_AREA_decompile "${CB_REPO}/subsystems/Decompiler/src")
set(CB_AREA_dotnet "${CB_REPO}/subsystems/DotNet/src")
set(CB_AREA_dotnet_client "${CB_REPO}/subsystems/DotNet.Client/src")
set(CB_AREA_emulate "${CB_REPO}/subsystems/Emulator/src")
set(CB_AREA_engine "${CB_REPO}/subsystems/Engine/src")
set(CB_AREA_exact "${CB_REPO}/subsystems/Verify.Exact/src")
set(CB_AREA_files "${CB_REPO}/sdk/CodeBreaker.Files/src")
set(CB_AREA_formats "${CB_REPO}/drivers/Formats/src")
set(CB_AREA_invert "${CB_REPO}/subsystems/Invert/src")
set(CB_AREA_java "${CB_REPO}/subsystems/Java/src")
set(CB_AREA_jobs "${CB_REPO}/kernel/Core.Jobs/src")
set(CB_AREA_knowledge "${CB_REPO}/kernel/Core.Knowledge/src")
set(CB_AREA_naming "${CB_REPO}/subsystems/Symbols.Naming/src")
set(CB_AREA_platforms "${CB_REPO}/drivers/Formats.Platforms/src")
set(CB_AREA_port "${CB_REPO}/subsystems/Port/src")
set(CB_AREA_recompile "${CB_REPO}/subsystems/Recompile/src")
set(CB_AREA_sdk "${CB_REPO}/sdk/CodeBreaker.Sdk/src")
set(CB_AREA_source "${CB_REPO}/subsystems/Source/src")
set(CB_AREA_store "${CB_REPO}/kernel/Core.Store/src")
set(CB_AREA_symbols "${CB_REPO}/subsystems/Symbols/src")
set(CB_AREA_toolchain "${CB_REPO}/subsystems/Toolchain/src")
set(CB_AREA_l2 "${CB_REPO}/subsystems/Language.L2/src")
set(CB_AREA_translate "${CB_REPO}/subsystems/Language/src")
set(CB_AREA_ui "${CB_REPO}/shells/CodeBreaker.App/src")
set(CB_AREA_verify "${CB_REPO}/subsystems/Verify/src")
set(CB_AREA_conform "${CB_REPO}/subsystems/Verify.Translate/src")
set(CB_AREA_xbox360 "${CB_REPO}/subsystems/Xbox360/src")
set(CB_AREA_xna "${CB_REPO}/subsystems/Xna/src")
# CodeBreaker in C++ (docs/development/cpp-guide.md, section 15): one tree, `src/`, one build. Each area is a static library
# (cb_core, cb_formats, cb_analyze ...), and each engine inside an area is one too (cb_xex, cb_pysupport, cb_dosexec,
# cb_pyfront, cb_decompiler ...); they link into the one executable `codebreaker` and the test executable `cb_tests`,
# which runs every module's `_test.cpp`. The decompiler engine's programs (decompiler.exe, pcodecheck.exe) are built
# beside them.
#
#   (in a vcvars64 shell, or any shell once cmake/ninja/cl are on PATH)
#   cmake -S src -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
#   cmake --build build
#   build/cb_tests.exe
#
# The program is the `codebreaker` target of this tree, built as <build folder>/Migrated/bin/<config>/codebreaker.exe.


include("${CB_ROOT}/build_lock.cmake")   # one build at a time in a build folder: two cut ninja's log short and the next rebuilds everything

option(CB_ASAN "build with AddressSanitizer: /fsanitize=address on MSVC, -fsanitize=address elsewhere (the test target is run under it once per module before merge)" OFF)

# the programs go straight into the build folder (<checkout>/build): build/codebreaker.exe, and the programs and DLLs beside it


set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
# The static libraries also go into a shared one (cbsdk); ELF needs position-independent code for that.
if(NOT WIN32)
  set(CMAKE_POSITION_INDEPENDENT_CODE ON)
endif()

# src: CodeBreaker's idiomatic C++ tree (docs/development/cpp-guide.md). One static library per area, one test
# executable for all of them. Adding an area = one `cb_area(<dir>)` line below; its `*_test.cpp` files join
# cb_tests automatically.

cmake_policy(SET CMP0091 NEW)        # MSVC_RUNTIME_LIBRARY is honoured (static CRT, as the other libraries)

set(CB_NATIVE_ROOT "${CB_REPO}/src")   # (Migration: the old src/ folder, which is no folder here; its parent is the repository)
set(CB_THIRD_PARTY "${CB_REPO}/thirdparty/Bundled")

# What differs by platform: the libraries sockets and process queries come from, the manifest a Windows executable carries,
# and the prebuilt engine libraries that go next to every executable (src/third_party/README.md).
if(WIN32)
  set(CB_SOCKET_LIBS ws2_32)
  set(CB_PROCESS_LIBS psapi)
  set(CB_MANIFEST cb.manifest)
  if(CMAKE_SIZEOF_VOID_P EQUAL 8)
    set(CB_PREBUILT_LIBS "${CB_THIRD_PARTY}/bin/unicorn.dll")
  else()
    set(CB_PREBUILT_LIBS "")   # (it is 64-bit: CodeBreaker's own x86 machine runs the code)
  endif()
else()
  set(CB_SOCKET_LIBS "")
  set(CB_PROCESS_LIBS "")
  set(CB_MANIFEST "")
  set(CB_PREBUILT_LIBS "")
  # The engine libraries the executables load from beside themselves: libraries built for this machine in CB_LINUX_DEPS
  # (docs/guides/linux.md), else third_party/bin.
  set(CB_LINUX_DEPS "${CB_NATIVE_ROOT}/../work/linux-deps/prefix/lib" CACHE PATH "Where libunicorn.so and the like were built to")
  foreach(lib libunicorn.so)
    foreach(dir "${CB_LINUX_DEPS}" "${CB_THIRD_PARTY}/bin")
      if(EXISTS "${dir}/${lib}")
        list(APPEND CB_PREBUILT_LIBS "${dir}/${lib}")
        break()
      endif()
    endforeach()
  endforeach()
endif()

# Compiler flags per compiler family (docs/development/cpp-guide.md, section 1). MSVC and clang-cl take cl's flags, GCC and Clang the GNU
# ones. Warnings are errors only under MSVC, the compiler whose warnings the code is held to; the others show theirs.
if(MSVC)
  set(CB_FLAGS_STRICT /permissive- /utf-8 /EHsc /W4 /Zc:__cplusplus /Zc:char8_t- /bigobj)
  if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
    list(APPEND CB_FLAGS_STRICT /WX)
  endif()
  set(CB_FLAGS_LIB /permissive- /utf-8 /EHsc /W3)
  set(CB_FLAGS_QUIET /W0)
else()
  set(CB_FLAGS_STRICT -finput-charset=UTF-8 -fexec-charset=UTF-8 -Wall -Wextra -fno-char8_t)
  set(CB_FLAGS_LIB -finput-charset=UTF-8 -fexec-charset=UTF-8)
  set(CB_FLAGS_QUIET -w)
  if(MINGW)
    list(APPEND CB_FLAGS_STRICT -Wa,-mbig-obj)   # (as /bigobj: more sections than COFF's default allows)
    list(APPEND CB_FLAGS_LIB -Wa,-mbig-obj)
  endif()
endif()

# The flags of docs/development/cpp-guide.md, section 1, applied to every cb_* target.
function(cb_apply_flags target)
  target_compile_features(${target} PUBLIC cxx_std_20)
  set_target_properties(${target} PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  target_include_directories(${target} PUBLIC ${CB_AREA_ROOTS} "${CB_THIRD_PARTY}" "${CB_THIRD_PARTY}/include")
  if(WIN32)
    target_compile_definitions(${target} PUBLIC NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE)
  endif()
  target_compile_options(${target} PRIVATE ${CB_FLAGS_STRICT})
  if(CB_ASAN)
    if(MSVC AND NOT CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
      target_compile_options(${target} PRIVATE /fsanitize=address /Z7)   # /Z7: debug info in each object, so the shared precompiled header works
      target_link_options(${target} PUBLIC /INCREMENTAL:NO /DEBUG)   # /DEBUG: a .pdb, so the sanitizer names the functions in its stacks
    else()   # GCC, Clang, clang-cl's GNU driver and MinGW: the GNU spelling
      target_compile_options(${target} PRIVATE -fsanitize=address -fno-omit-frame-pointer -g)
      target_link_options(${target} PUBLIC -fsanitize=address)
    endif()
  endif()
  cb_speed_up(${target})
endfunction()

# Build speed (2026-11-11: a cold build was the fleet's bottleneck). CB_UNITY compiles each target's sources in
# batches of CB_UNITY_BATCH as one translation unit; a source with its own compile options or include folders is left
# out by CMake, and one that cannot share a unit (file-local names that collide) is marked SKIP_UNITY_BUILD_INCLUSION.
# CB_PCH parses the standard headers every file uses once (core/pch.hpp) and reuses that one header in every target.
option(CB_UNITY "compile src in unity batches" ON)
set(CB_UNITY_BATCH 8 CACHE STRING "sources per unity batch")
option(CB_PCH "precompile the standard headers of src" ON)
# Sources that cannot share a unity unit: they define file-local helpers with the same names as a neighbour's. A source can also say so itself with a "// cb-unity: alone" comment.
set(CB_UNITY_ALONE
  port/old_c_passes.cpp port/union_views.cpp source/vxd/symbols.cpp knowledge/value.cpp)
# The tests that cannot share a unity unit with their neighbours (file-scope using-directives, same-named helpers): each its own unit.
list(APPEND CB_UNITY_ALONE
  decompile/origin_test.cpp
  engine/analysis/observe_test.cpp
  analyze/ppc_calls_test.cpp
  build/arm_asm_test.cpp
  l2/backends/c/passes.cpp
  l2/backends/c/passes2.cpp
  l2/backends/c/module.cpp
  l2/backends/c/entry.cpp
  l2/backends/c/emit.cpp
  l2/backends/c/tree.cpp
  l2/backends/c/writer.cpp
  symbols/runtime_library_test.cpp
  exact/draft/candidates_test.cpp
  exact/link_test.cpp
  decompile/arm_test.cpp
  decompile/frame16_test.cpp
  decompile/m6502_test.cpp
  decompile/shape16_test.cpp
  decompile/z80_test.cpp
  emulate/emulator_test.cpp
  emulate/windows16_test.cpp
  engine/win16_test.cpp
  exact/draft/forms_test.cpp
  exact/draft/shapes_test.cpp
  exact/draft/text_test.cpp
  exact/fixupp_test.cpp
  exact/recut_test.cpp
  exact/seed_test.cpp
  formats/fonts_test.cpp
  formats/inspect_test.cpp
  formats/omf_test.cpp
  formats/xbox/crypto/xecrypt_test.cpp
  formats/xbox/nand_test.cpp
  invert/command_test.cpp
  invert/early_c_forward_test.cpp
  java/apimap_test.cpp
  java/projects/minecraft/controller_nav_test.cpp
  java/projects/minecraft/keybind_mark_test.cpp
  port/asmdata_test.cpp
  port/old_c_text_test.cpp
  port/real_program_test.cpp
  port/sanitize_run_test.cpp
  recompile/config_test.cpp
  source/ne_asm/segdiff_test.cpp
  source/placement_test.cpp
  symbols/demangle_test.cpp
  symbols/libraries/omf_test.cpp
  symbols/libraries/package_test.cpp
  translate/backends/c_test.cpp
  translate/backends/java_libc_test.cpp
  translate/dotnet/package_test.cpp
  translate/l2_test.cpp
  verify/concolic_test.cpp
  verify/gate16/contract16_test.cpp
  verify/teeth_test.cpp
  translate/backends/java_objects_test.cpp
)
function(cb_unity target sources)
  if(NOT CB_UNITY)
    return()
  endif()
  # Each source goes into the unit its path hashes to, not the unit its place in the list gives: adding or removing a file then recompiles only
  # its own unit, not every unit after it (2026-11-19). The number of units is the power of two at or above count / CB_UNITY_BATCH, so it
  # changes (and every unit of the target is made again) only when a target doubles or halves.
  list(LENGTH sources count)
  math(EXPR want "(${count} + ${CB_UNITY_BATCH} - 1) / ${CB_UNITY_BATCH}")
  set(units 1)
  while(units LESS want)
    math(EXPR units "${units} * 2")
  endwhile()
  set_target_properties(${target} PROPERTIES UNITY_BUILD ON UNITY_BUILD_MODE GROUP)
  foreach(src IN LISTS sources)
    string(REGEX MATCH "/(kernel|drivers|subsystems|sdk|shells)/([^/]+)/(src|tests)/(.*)$" unity_match "${src}")   # the old area-relative path: units as before the de-nesting
    set(unity_comp "${CMAKE_MATCH_2}")
    set(unity_rest "${CMAKE_MATCH_4}")
    set(unity_area "${CB_ONE_AREA_${unity_comp}}")
    if(unity_area AND NOT unity_rest MATCHES "^${unity_area}/")
      set(rel "${unity_area}/${unity_rest}")
    else()
      set(rel "${unity_rest}")
    endif()
    file(READ "${src}" text)
    # windows.h defines macros (far, near, pascal, min, LoadLibrary...) that would leak into the next file of the unit
    # (the compiler's front end gives its files the same names for the same steps of different generators)
    # (or the source says so itself: a "cb-unity: alone" comment)
    # (unicorn.h includes windows.h on Windows, so a source using the emulator's table is alone too)
    if(rel IN_LIST CB_UNITY_ALONE OR rel MATCHES "(^|/)Windows/" OR src MATCHES "/(build|tests)/(front|link|rc)/" OR text MATCHES "<[Ww]indows\\.h>" OR text MATCHES "unicorn_api\\.hpp|<unicorn/" OR text MATCHES "cb-unity: alone")
      set_source_files_properties("${src}" PROPERTIES SKIP_UNITY_BUILD_INCLUSION ON)
    else()
      string(MD5 hash "${rel}")
      string(SUBSTRING "${hash}" 0 6 hash)
      math(EXPR unit "0x${hash} % ${units}")
      set_source_files_properties("${src}" PROPERTIES UNITY_GROUP "u${unit}")
    endif()
  endforeach()
endfunction()
function(cb_speed_up target)
  if(CB_PCH)
    if(target STREQUAL "cb_core")
      target_precompile_headers(cb_core PRIVATE "${CB_REPO}/kernel/Runtime/include/core/pch.hpp")
    elseif(target STREQUAL "cb_tests")   # (its own: the test files are compiled at /Od, and a precompiled header is used only with the options it was made with)
      target_precompile_headers(cb_tests PRIVATE "${CB_REPO}/kernel/Runtime/include/core/pch.hpp")
    elseif(TARGET cb_core)
      target_precompile_headers(${target} REUSE_FROM cb_core)
    endif()
  endif()
endfunction()

# cb_area(<dir>): static library cb_<dir> from <dir>/*.cpp (not *_test.cpp, not *_main.cpp); the area's tests
# are collected for cb_tests.
set_property(GLOBAL PROPERTY CB_TEST_SOURCES "")
set_property(GLOBAL PROPERTY CB_AREAS "")
# The engines that live inside an area but are built by their own rules (their own CMakeLists.txt, flags and programs:
# the decompiler, the DOS runner, the Python parser, the XEX tools, the Open Watcom compiler and linker...). An
# area's library never takes their sources; each is added below with add_subdirectory or compiled by its own rules.
set(CB_ENGINE_DIRS
  decompile/engine exact/emu/dosexec l2/support translate/frontends/python/pyfront formats/xex
  third_party build/x86link build/x86cc build/codegen16 build/codegen32 build/replay build/compare)
# The L2 hub (app/layers_test.cpp, area_of): the typed tree, its index, rewriting helpers and desugaring, and its documents, the library facade every caller writes C and C++17
# through (native_l2), the C and C++17 back ends on the tree, the Java object model they share and the literal and tree helpers every L2 back end uses (l2_kit). It lives in translate/ but is
# its own library, cb_l2, a layer below everything that emits into it (the decompiler included), so translate's library is not
# needed by the layers under it.
file(GLOB_RECURSE CB_L2_SOURCES CONFIGURE_DEPENDS "${CB_SRC_l2}/*.cpp")   # (stage 2: the hub has its own area, l2/)
list(FILTER CB_L2_SOURCES EXCLUDE REGEX "/src/l2/support/|/testdata/")
list(FILTER CB_L2_SOURCES EXCLUDE REGEX "_test\\.cpp$")
# A component's operating-system code is in folders named Windows and Posix (RULES.md, rule 13): only this system's is built.
if(WIN32)
  set(CB_PLATFORM_FOLDER Windows)
  set(CB_OTHER_PLATFORM Posix)
else()
  set(CB_PLATFORM_FOLDER Posix)
  set(CB_OTHER_PLATFORM Windows)
endif()
function(cb_area dir)
  string(REGEX REPLACE "([][+.*()^$?|{}\\])" "\\\\\\1" area_root_re "${CB_ROOT}")   # the checkout path as a literal inside a regex
  list(TRANSFORM CB_SRC_${dir} APPEND "/*.cpp" OUTPUT_VARIABLE source_globs)   # (an area may span folders: formats and its drivers)
  list(TRANSFORM CB_TESTS_${dir} APPEND "/*_test.cpp" OUTPUT_VARIABLE test_globs)
  file(GLOB_RECURSE sources CONFIGURE_DEPENDS ${source_globs})
  file(GLOB_RECURSE tests CONFIGURE_DEPENDS ${test_globs})
  list(FILTER sources EXCLUDE REGEX "(_test|_main)\\.cpp$")
  list(FILTER sources EXCLUDE REGEX "/testdata/")   # test inputs, not the area's code
  list(FILTER sources EXCLUDE REGEX "/src/(.*/)?${CB_OTHER_PLATFORM}/")
  list(FILTER sources EXCLUDE REGEX "/src/driver/")   # a family's driver DLL (its own CMakeLists.txt), not the area's library
  list(FILTER tests EXCLUDE REGEX "/testdata/")
  list(FILTER tests EXCLUDE REGEX "/tests/(.*/)?${CB_OTHER_PLATFORM}/")
  foreach(engine IN LISTS CB_ENGINE_DIRS)
    list(FILTER sources EXCLUDE REGEX "/src/${engine}/")
    list(FILTER tests EXCLUDE REGEX "/src/${engine}/")
  endforeach()
  list(REMOVE_ITEM sources ${CB_L2_SOURCES})   # (cb_l2's, though they sit in translate/)
  add_library(cb_${dir} STATIC ${sources})
  cb_apply_flags(cb_${dir})
  cb_unity(cb_${dir} "${sources}")
  set_property(GLOBAL APPEND PROPERTY CB_AREAS cb_${dir})
  get_property(all_tests GLOBAL PROPERTY CB_TEST_SOURCES)
  set_property(GLOBAL PROPERTY CB_TEST_SOURCES ${all_tests} ${tests})
  set_property(GLOBAL APPEND PROPERTY CB_AREA_TESTS_${dir} ${tests})   # for cb_tests_<area> (end of this file)
endfunction()

# CodeBreaker's XEX engine (formats/xex: the parser, the basefile's decryption and decompression, the conversions), the
# library cb_xex: cb::formats::xex parses, writes basefiles and runs `codebreaker xex` with it; the tests of
# cb::formats::lzx use its decoder as the independent oracle.
include("${CB_REPO}/drivers/Formats.Xbox/src/formats/xex/CMakeLists.txt")

# zlib 1.3.1 (MSZIP; third_party/zlib, with crc32() from its zcrc32.c): the program's and the decompiler engine's; a C
# library compiled as it is.
enable_language(C)
if(WIN32)
  enable_language(RC)   # (codebreaker.exe's icon and version information: app/codebreaker.rc)
endif()
file(GLOB CB_ZLIB_SOURCES CONFIGURE_DEPENDS "${CB_THIRD_PARTY}/zlib/*.c")
add_library(cb_zlib STATIC ${CB_ZLIB_SOURCES})
set_target_properties(cb_zlib PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
target_include_directories(cb_zlib PUBLIC "${CB_THIRD_PARTY}/zlib")
target_compile_options(cb_zlib PRIVATE ${CB_FLAGS_QUIET})
target_compile_definitions(cb_zlib PRIVATE _CRT_SECURE_NO_WARNINGS)

cb_area(core)
if(WIN32)
  include("${CMAKE_CURRENT_LIST_DIR}/DelayImports.cmake")   # (what Windows XP does not have)
  cb_delay_import(cb_late_bcrypt bcrypt)
  if(MINGW AND CMAKE_SIZEOF_VOID_P EQUAL 4)
    cb_delay_import(cb_late_kernel32 kernel32 GetDynamicTimeZoneInformation QueryFullProcessImageNameW)
    cb_delay_import(cb_late_psapi psapi EnumProcessModulesEx)
    target_link_libraries(cb_core PUBLIC cb_late_kernel32 cb_late_psapi psapi)
  endif()
  target_link_libraries(cb_core PUBLIC cb_late_bcrypt ws2_32 winhttp)   # (winhttp: core/http, the downloads of a game version)
else()
  find_package(Threads REQUIRED)
  target_link_libraries(cb_core PUBLIC Threads::Threads ${CMAKE_DL_LIBS})   # (std::thread; dlopen for the engine libraries)
  find_package(OpenSSL REQUIRED)
  target_include_directories(cb_core PRIVATE ${OPENSSL_INCLUDE_DIR})   # (its headers only: openssl_posix.cpp finds the libraries, 3 or 4, when the program runs. core/crypto_cipher_posix.cpp: random bytes, AES/DES, RSA; Windows uses CNG. SSL: core/http_posix.cpp)
endif()
# A test file is named only where it exists: the release's source archive leaves the tests out (.gitattributes), and it must still configure.
function(cb_add_test_source file)
  if(EXISTS "${file}")
    set_property(GLOBAL APPEND PROPERTY CB_TEST_SOURCES "${file}")
  endif()
endfunction()
# The SQLite amalgamation (third_party/sqlite; third-party C, its own flags).
set(CB_SQLITE_DIR "${CB_THIRD_PARTY}/sqlite")
add_library(cb_sqlite3 STATIC "${CB_SQLITE_DIR}/sqlite3.c")
target_include_directories(cb_sqlite3 PUBLIC "${CB_SQLITE_DIR}")
# (TEMP_STORE=2: what undoes one statement of a transaction is kept in memory. In a file of the temporary folder it was most of what a
# decompile wrote: 165 MB for 48 MB of results.)
target_compile_definitions(cb_sqlite3 PRIVATE SQLITE_THREADSAFE=1 SQLITE_TEMP_STORE=2 _CRT_SECURE_NO_WARNINGS)
target_compile_options(cb_sqlite3 PRIVATE ${CB_FLAGS_QUIET})
if(WIN32 AND CMAKE_SIZEOF_VOID_P EQUAL 4)
  target_compile_options(cb_sqlite3 PRIVATE -include cb_windows_xp.h)   # (the 32-bit program runs on Windows XP)
endif()
set_target_properties(cb_sqlite3 PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# The toolchain drivers (docs/sdk/README.md, rule 3, layer 1): where each compiler and assembler is and how it runs (OpenWatcom,
# Microsoft C 6), and the DOS hosting that runs the period tools (the native DOS runner).
cb_area(toolchain)
cb_area(database)
cb_area(cache)
cb_area(knowledge_base)
cb_area(base)
cb_area(build)
cb_area(knowledge)
# The program database (the fact store, over cb::base::sqlite).
cb_area(engine)
cb_area(jobs)
cb_area(platforms)
# What CodeBreaker made of every program it was given (reach); the platform registry, the media readers and the
# function store's tally reach it through Services.
cb_area(coverage)

# memcap <MB> <program> [args...]: runs a program in a job object with a commit limit (app/Windows/memcap_main.cpp). Built on request.
if(WIN32)
  add_executable(memcap EXCLUDE_FROM_ALL ${CB_REPO}/shells/CodeBreaker.App/src/app/Windows/memcap_main.cpp)
  set_target_properties(memcap PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  target_compile_options(memcap PRIVATE ${CB_FLAGS_LIB})   # (a standalone Win32 program: its own flags, narrow Win32 calls)
endif()

# CodeBreaker.exe at the top of a download: opens the window without a console (app/Windows/window_starter_main.cpp).
if(WIN32)
  add_executable(cb_window_starter WIN32 ${CB_REPO}/shells/CodeBreaker.App/src/app/Windows/window_starter_main.cpp ${CB_REPO}/shells/CodeBreaker.App/src/app/codebreaker.rc)
  set_target_properties(cb_window_starter PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  target_compile_options(cb_window_starter PRIVATE ${CB_FLAGS_LIB})
endif()

# The host the worker tests start: a program with a few kinds of share (jobs/worker_probe_main.cpp).
if(EXISTS ${CB_REPO}/kernel/Core.Jobs/tests/worker_probe_main.cpp)   # (a source tree without its test files, such as an archive, has none)
  add_executable(cb_worker_probe ${CB_REPO}/kernel/Core.Jobs/tests/worker_probe_main.cpp)
  cb_apply_flags(cb_worker_probe)
  target_link_libraries(cb_worker_probe PRIVATE cb_jobs cb_core)
endif()

cb_area(verify)
cb_area(conform)

cb_area(app)
include("${CB_REPO}/cmake/Parts.cmake")
cb_find_parts(cb_app)
if(WIN32)
  target_compile_definitions(cb_app PRIVATE _WIN32_WINNT=0x0A00 WINVER=0x0A00)   # (Windows 10: the per-monitor DPI functions; MinGW's headers default lower)
  cb_delay_import(cb_late_d2d1 d2d1)
  cb_delay_import(cb_late_dwrite dwrite)
  cb_delay_import(cb_late_gdiplus gdiplus)
  target_link_libraries(cb_app PUBLIC cb_late_d2d1 cb_late_dwrite cb_late_gdiplus gdiplus windowscodecs comdlg32 ole32 oleaut32 shell32 uuid user32 advapi32)   # (the window: Direct2D, DirectWrite, GDI+, WIC, the file dialogs, drag and drop; gdiplus itself has a few objects of its C++ classes in MinGW)
  if(NOT MINGW)   # (MSVC and Clang: the notification is a Windows toast, made with the Windows Runtime; MinGW's is a balloon: window_shell_win.cpp)
    target_link_libraries(cb_app PUBLIC runtimeobject)
  endif()
else()
  # The window (app/Posix/window_*.cpp) is made with X11, Cairo and Pango. Only their development files are needed here: the program opens the
  # libraries themselves when a window is asked for, and its commands work without them. Without the files the window is left out.
  find_package(PkgConfig QUIET)
  if(PkgConfig_FOUND)
    pkg_check_modules(CB_DESKTOP QUIET x11 cairo-xlib pangocairo)
  endif()
  get_target_property(cb_app_sources cb_app SOURCES)
  if(CB_DESKTOP_FOUND)
    target_include_directories(cb_app SYSTEM PRIVATE ${CB_DESKTOP_INCLUDE_DIRS})
    list(FILTER cb_app_sources EXCLUDE REGEX "app/Posix/window_none\\.cpp$")
  else()
    message(STATUS "CodeBreaker's window is left out: it needs the development files of X11, Cairo and Pango (Ubuntu: libx11-dev libcairo2-dev libpango1.0-dev)")
    list(FILTER cb_app_sources EXCLUDE REGEX "app/Posix/(window_(canvas|exchange|host|shell)_[a-z0-9_]*|desktop_libraries)\\.cpp$")
  endif()
  set_property(TARGET cb_app PROPERTY SOURCES ${cb_app_sources})
  target_link_libraries(cb_app PUBLIC ${CMAKE_DL_LIBS})
endif()

# (zlib for the jar and PNG readers of java/console is the cb_zlib above)
cb_area(java)


# The decompiler engine (decompile/engine): cb_decompiler, and decompiler.exe and pcodecheck.exe, which cb::decompile and
# cb::emulate::pcode start (they are built beside the program and its tests).
include("${CB_REPO}/kernel/Core.Decompiler/src/decompile/engine/CMakeLists.txt")
cb_area(decompile)

cb_area(analyze)

# The DOS executive (exact/emu/dosexec): cb_dosexec, which cb::exact::emu::dos calls in-process.
include("${CB_REPO}/subsystems/Verify.Exact/src/exact/emu/dosexec/CMakeLists.txt")
cb_area(exact)

cb_area(compare)
cb_area(emulate)

cb_area(formats)
cb_area(files)
include("${CB_REPO}/drivers/Formats/src/embed.cmake")   # text files of config/ built into the program as character arrays
set(CB_CONFIG "${CB_REPO}/config")
file(GLOB CB_FMT_FILES CONFIGURE_DEPENDS "${CB_CONFIG}/formats/*.fmt")   # (also read by generate_formats.cmake)
list(SORT CB_FMT_FILES)
cb_embed_folder("${CMAKE_BINARY_DIR}/formats_embedded.cpp" cb::formats::engine EmbeddedFormat kEmbeddedFormats kEmbeddedFormatCount "${CB_CONFIG}/formats/*.fmt")   # (formats/format_builtin)
cb_embed_file("${CMAKE_BINARY_DIR}/language_embedded.cpp" cb::formats::language kEmbeddedSignatures "${CB_CONFIG}/knowledge/language/signatures.txt")   # (formats/language)
cb_embed_folder("${CMAKE_BINARY_DIR}/nids_embedded.cpp" cb::formats::nids EmbeddedNids kEmbeddedNids kEmbeddedNidsCount "${CB_CONFIG}/nids/*.nids")   # (formats/nid_data: the consoles' function-ID tables)
target_sources(cb_formats PRIVATE "${CMAKE_BINARY_DIR}/formats_embedded.cpp" "${CMAKE_BINARY_DIR}/language_embedded.cpp" "${CMAKE_BINARY_DIR}/nids_embedded.cpp")
include("${CB_REPO}/drivers/Formats/src/generate_formats.cmake")   # the descriptions as typed C++ readers (format_gen; docs/development/format-readers.md)
add_executable(format_check EXCLUDE_FROM_ALL ${CB_REPO}/drivers/Formats.Platforms/src/format_check_main.cpp)   # the format engine's tree of a file, diffed against the hand-written reader
cb_apply_flags(format_check)
target_link_libraries(format_check PRIVATE cb_platforms cb_formats cb_core)

# The kernel's build tools (kernel/Core.BuildTools): OpenWatcom's linker, wlink (build/x86link), and its C compilers, wcc and wcc386
# (build/x86cc, their globals renamed per target), from their own source, and the host that runs them (build/tools). Off Windows
# they call Windows' C library functions that build/host/Posix gives (it is in cb_build_tools, which links them; they link it back).
add_subdirectory(${CB_REPO}/kernel/Core.BuildTools/src/build/x86link "${CMAKE_BINARY_DIR}/wlink")
add_subdirectory(${CB_REPO}/kernel/Core.BuildTools/src/build/x86cc "${CMAKE_BINARY_DIR}/x86cc")
# WinCompiler's 16-bit code generator (build/codegen16; docs/development/own-compiler.md). cb_build_tools links it for WinCompiler's front end; wcc gives it its
# functions too.
file(GLOB CB_CODEGEN16_SOURCES CONFIGURE_DEPENDS "${CB_REPO}/kernel/Core.BuildTools/src/build/codegen16/*.cpp")
add_library(cb_codegen16 STATIC ${CB_CODEGEN16_SOURCES})
cb_apply_flags(cb_codegen16)
target_link_libraries(cb_wcc_i86 INTERFACE "$<LINK_ONLY:cb_codegen16>")   # (none of its flags: they are not the old C sources')
# ... and the 32-bit one (build/codegen32), which wcc386 uses as well. It takes the tree and some passes of the other.
file(GLOB CB_CODEGEN32_SOURCES CONFIGURE_DEPENDS "${CB_REPO}/kernel/Core.BuildTools/src/build/codegen32/*.cpp")
add_library(cb_codegen32 STATIC ${CB_CODEGEN32_SOURCES})
cb_apply_flags(cb_codegen32)
target_link_libraries(cb_codegen32 PUBLIC cb_codegen16)
target_link_libraries(cb_wcc_386 INTERFACE "$<LINK_ONLY:cb_codegen32>")
cb_area(build_tools)
target_link_libraries(cb_build_tools PRIVATE cb_codegen32 cb_codegen16)   # (WinCompiler's; the next line's are OpenWatcom's)
target_link_libraries(cb_build_tools PUBLIC cb_wlink cb_wcc_i86 cb_wcc_386)
if(NOT WIN32)
  foreach(tool cb_wlink_support cb_wlink cb_wcc_i86 cb_wcc_386)
    target_link_libraries(${tool} PRIVATE cb_build_tools)
  endforeach()
endif()
# (what the compilers are made of, for the keys of cached compiles: build/x86cc/identity.cmake)
file(GLOB_RECURSE CB_X86CC_FILES CONFIGURE_DEPENDS "${CB_REPO}/kernel/Core.BuildTools/src/build/x86cc/*" "${CB_REPO}/kernel/Core.BuildTools/src/build/codegen16/*" "${CB_REPO}/kernel/Core.BuildTools/src/build/codegen32/*" "${CB_REPO}/kernel/Core.BuildTools/include/build/codegen16/*")
set(CB_X86CC_IDENTITY_DIR "${CMAKE_BINARY_DIR}/generated/x86cc")
add_custom_command(OUTPUT "${CB_X86CC_IDENTITY_DIR}/identity.stamp" BYPRODUCTS "${CB_X86CC_IDENTITY_DIR}/x86cc_identity.hpp"
  COMMAND "${CMAKE_COMMAND}" "-DROOT=${CB_REPO}/kernel/Core.BuildTools/src/build/x86cc" "-DOUT=${CB_X86CC_IDENTITY_DIR}/x86cc_identity.hpp"
          -P "${CB_REPO}/kernel/Core.BuildTools/src/build/x86cc/identity.cmake"
  COMMAND "${CMAKE_COMMAND}" -E touch "${CB_X86CC_IDENTITY_DIR}/identity.stamp"
  DEPENDS ${CB_X86CC_FILES} VERBATIM)
add_custom_target(cb_x86cc_identity DEPENDS "${CB_X86CC_IDENTITY_DIR}/identity.stamp")
add_dependencies(cb_build_tools cb_x86cc_identity)
target_include_directories(cb_build_tools PRIVATE "${CB_X86CC_IDENTITY_DIR}")
# (and what CodeBreaker's own compiler, linker and assembler are made of: build/tools/identity.cmake)
set(CB_OWN_TOOLS_SOURCES "${CB_REPO}/kernel/Core.BuildTools/src/build")
file(GLOB_RECURSE CB_OWN_TOOLS_FILES CONFIGURE_DEPENDS "${CB_OWN_TOOLS_SOURCES}/front/*" "${CB_OWN_TOOLS_SOURCES}/codegen16/*" "${CB_OWN_TOOLS_SOURCES}/codegen32/*" "${CB_OWN_TOOLS_SOURCES}/link/*"
  "${CB_OWN_TOOLS_SOURCES}/masm/*" "${CB_OWN_TOOLS_SOURCES}/rc/resource_file.*" "${CB_REPO}/kernel/Core.BuildTools/include/build/codegen16/*" "${CB_REPO}/kernel/Core.Assembler/src/*"
  "${CB_REPO}/kernel/Core.Assembler/include/*")
set(CB_OWN_TOOLS_IDENTITY_DIR "${CMAKE_BINARY_DIR}/generated/own_tools")
add_custom_command(OUTPUT "${CB_OWN_TOOLS_IDENTITY_DIR}/identity.stamp" BYPRODUCTS "${CB_OWN_TOOLS_IDENTITY_DIR}/own_tools_identity.hpp"
  COMMAND "${CMAKE_COMMAND}" "-DKERNEL=${CB_REPO}/kernel" "-DOUT=${CB_OWN_TOOLS_IDENTITY_DIR}/own_tools_identity.hpp" -P "${CB_OWN_TOOLS_SOURCES}/tools/identity.cmake"
  COMMAND "${CMAKE_COMMAND}" -E touch "${CB_OWN_TOOLS_IDENTITY_DIR}/identity.stamp"
  DEPENDS ${CB_OWN_TOOLS_FILES} "${CB_OWN_TOOLS_SOURCES}/tools/identity.cmake" VERBATIM)
add_custom_target(cb_own_tools_identity DEPENDS "${CB_OWN_TOOLS_IDENTITY_DIR}/identity.stamp")
add_dependencies(cb_build_tools cb_own_tools_identity)
target_include_directories(cb_build_tools PRIVATE "${CB_OWN_TOOLS_IDENTITY_DIR}")
# and the assembler (kernel/Core.Assembler)
cb_area(assembler)
# The proof of both tools against the captured runs (build/replay): a library of its own that only cb_tests and the replay programs
# link (x86cc_replay / x86link_replay <corpus> <scratch> <watcom rel folder>), so codebreaker.exe does not carry it.
add_library(cb_build_replay STATIC ${CB_REPO}/subsystems/Build/src/build/replay/replay_case.cpp ${CB_REPO}/subsystems/Build/src/build/replay/x86cc_replay.cpp ${CB_REPO}/subsystems/Build/src/build/replay/x86link_replay.cpp)
cb_apply_flags(cb_build_replay)
cb_add_test_source("${CB_REPO}/subsystems/Build/src/build/replay/x86cc_replay_test.cpp")
cb_add_test_source("${CB_REPO}/subsystems/Build/src/build/replay/x86link_replay_test.cpp")
add_executable(x86cc_replay EXCLUDE_FROM_ALL ${CB_REPO}/subsystems/Build/src/build/replay/x86cc_replay_main.cpp)
cb_apply_flags(x86cc_replay)
target_link_libraries(x86cc_replay PRIVATE cb_build_replay)
add_executable(x86link_replay EXCLUDE_FROM_ALL ${CB_REPO}/subsystems/Build/src/build/replay/x86link_replay_main.cpp)
cb_apply_flags(x86link_replay)
target_link_libraries(x86link_replay PRIVATE cb_build_replay)
# What CodeBreaker's C compiler makes of small C functions beside what Microsoft's made of them (build/compare): a library of its own, for
# cb_tests and for cb_compiler_compare <folder>, which a change to the compiler is measured with.
add_library(cb_build_compare STATIC ${CB_REPO}/subsystems/Build/src/build/compare/compiler_compare.cpp ${CB_REPO}/subsystems/Build/src/build/compare/compiler_run.cpp ${CB_REPO}/subsystems/Build/src/build/compare/compiler_run_32.cpp ${CB_REPO}/subsystems/Build/src/build/compare/recorded_results.cpp ${CB_REPO}/subsystems/Build/src/build/compare/random_kinds.cpp ${CB_REPO}/subsystems/Build/src/build/compare/program_run16.cpp ${CB_REPO}/subsystems/Build/src/build/compare/program_run16_windows.cpp ${CB_REPO}/subsystems/Build/src/long_routines16.cpp ${CB_REPO}/subsystems/Build/src/library_routines32.cpp ${CB_REPO}/subsystems/Build/src/library_routines32_exceptions.cpp ${CB_REPO}/subsystems/Build/src/library_routines32_math.cpp ${CB_REPO}/subsystems/Build/src/library_routines32_names.cpp ${CB_REPO}/subsystems/Build/src/library_routines32_types.cpp)
cb_apply_flags(cb_build_compare)
target_link_libraries(cb_build_compare PUBLIC cb_toolchain cb_build_tools cb_formats cb_symbols cb_core)
cb_add_test_source("${CB_REPO}/subsystems/Build/src/build/compare/compiler_compare_test.cpp")
cb_add_test_source("${CB_REPO}/subsystems/Build/src/build/compare/compiler_run_test.cpp")
cb_add_test_source("${CB_REPO}/subsystems/Build/src/build/compare/compiler_run_32_test.cpp")
cb_add_test_source("${CB_REPO}/subsystems/Build/src/build/compare/random_kinds_test.cpp")
cb_add_test_source("${CB_REPO}/subsystems/Build/src/build/compare/front_run_test.cpp")
cb_add_test_source("${CB_REPO}/subsystems/Build/src/build/compare/program_run16_test.cpp")
cb_add_test_source("${CB_REPO}/subsystems/Build/src/build/compare/c_library16_test.cpp")
cb_add_test_source("${CB_REPO}/subsystems/Build/src/build/compare/frame_helper16_test.cpp")
add_executable(cb_compiler_compare EXCLUDE_FROM_ALL ${CB_REPO}/subsystems/Build/src/build/compare/compiler_compare_main.cpp)
cb_apply_flags(cb_compiler_compare)
target_link_libraries(cb_compiler_compare PRIVATE cb_build_compare)
# A 16-bit program run in the emulator, for tools/tests/no_toolchains.cjs: cb_run16 PROGRAM FOLDER [WORD...]. (Beside codebreaker.exe with every build; not in a release.)
add_executable(cb_run16 ${CB_REPO}/subsystems/Build/src/build/compare/program_run16_main.cpp)
cb_apply_flags(cb_run16)
target_link_libraries(cb_run16 PRIVATE cb_build_compare)
cb_area(recompile)

# The recompiler's own pieces (the p-code translator, disassembler, the title project) and the source writers (placement, assembly,
# the NE assembly tools).
cb_area(source)

cb_area(invert)

cb_area(port)

cb_area(symbols)

# The naming pipeline (docs/sdk/README.md, rule 3, layer 3): the namer that puts a function's names together, identify, the workbench,
# the debug build and its estimate, the proposals. The names as data stay in symbols (symbols/name_data.hpp).
cb_area(naming)

cb_area(xna)

# .NET: the ECMA-335 metadata reader (dotnet/metadata) and the decompiler ported from ILSpy (dotnet/decompiler):
# docs/design/dotnet.md.
cb_area(dotnet)
cb_area(dotnet_client)   # (what the program calls it through: the .NET code itself is in DotNet.dll, subsystems/DotNet/src/driver)

# The translator's back ends, front ends and the whole-program judge; the interface's helpers (the window is
# app/window_*: docs/development/cpp-guide.md, section 16).
# pyfront: the Python parser the translator's Python front end reads programs with (translate/frontends/python/pyfront).
include("${CB_REPO}/subsystems/Language.Python/src/translate/frontends/python/pyfront/CMakeLists.txt")
# pysupport: Python's value semantics (py::V, str, json, re) and the L2 schema check, which the back ends on the typed tree use (translate/support).
include("${CB_REPO}/subsystems/Language.L2/src/l2/support/CMakeLists.txt")

add_library(cb_l2 STATIC ${CB_L2_SOURCES})
cb_apply_flags(cb_l2)
cb_unity(cb_l2 "${CB_L2_SOURCES}")
file(GLOB_RECURSE CB_L2_TESTS CONFIGURE_DEPENDS "${CB_TESTS_l2}/*_test.cpp")   # (its tests join cb_tests, as an area's do)
list(FILTER CB_L2_TESTS EXCLUDE REGEX "/testdata/")
set_property(GLOBAL APPEND PROPERTY CB_TEST_SOURCES ${CB_L2_TESTS})
cb_area(translate)
foreach(part prelude.swift:kPrelude runtime.h:kRuntimeH runtime.c:kRuntimeC)   # (the Swift compiler's own part of every program: translate/frontends/swift/program.cpp)
  string(REPLACE ":" ";" part "${part}")
  list(GET part 0 file)
  list(GET part 1 array)
  cb_embed_file("${CMAKE_BINARY_DIR}/swift_${array}_embedded.cpp" cb::translate::frontends::swift ${array} "${CB_CONFIG}/swift/${file}")
  target_sources(cb_translate PRIVATE "${CMAKE_BINARY_DIR}/swift_${array}_embedded.cpp")
endforeach()
cb_area(ui)

target_link_libraries(cb_verify PRIVATE ${CB_SOCKET_LIBS})

# The native program the decompiler's tests start in place of decompiler.exe (subsystems/Decompiler/tests), built beside cb_tests.
if(EXISTS ${CB_REPO}/subsystems/Decompiler/tests/fake_decompiler_main.cpp)   # (a source tree without its test files, such as an archive, has none)
  add_executable(cb_fake_decompiler ${CB_REPO}/subsystems/Decompiler/tests/fake_decompiler_main.cpp)
  cb_apply_flags(cb_fake_decompiler)
  target_link_libraries(cb_fake_decompiler PRIVATE cb_core)
endif()

# The machine setup16's tests start in place of QEMU (verify/gate16/fake_qemu_main.cpp), built beside cb_tests.
add_executable(cb_fake_qemu ${CB_REPO}/subsystems/Verify/src/gate16/fake_qemu_main.cpp)
cb_apply_flags(cb_fake_qemu)
target_link_libraries(cb_fake_qemu PRIVATE cb_core ${CB_SOCKET_LIBS})   # (cb_core: the socket and the environment)


# Where the function store is, opening it, and what `codebreaker versions` asks of it (the Ledger over the corpus, the store and the bodies).
cb_area(store)


target_link_libraries(cb_ui PUBLIC ${CB_SOCKET_LIBS})
target_link_libraries(cb_verify PRIVATE ${CB_SOCKET_LIBS})


# The prebuilt Unicorn DLL goes next to every executable that loads them.
function(cb_copy_prebuilt_dlls target)
  if(NOT CB_PREBUILT_LIBS)
    return()
  endif()
  add_custom_command(TARGET ${target} POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${CB_PREBUILT_LIBS} "$<TARGET_FILE_DIR:${target}>")
endfunction()

# The SDK (docs/sdk/README.md): include/cb implemented in src/sdk (the area cb_sdk), cbsdk.dll, its install layout and find_package config.
cb_area(sdk)
include("${CB_REPO}/sdk/CodeBreaker.Sdk/src/sdk.cmake")

# ---- the test executable: every area's tests, compiled straight into it (a static library would let the
# linker drop test objects nothing references) -------------------------------------------------------------
get_property(CB_ALL_TESTS GLOBAL PROPERTY CB_TEST_SOURCES)
# (a source tree without its test files, such as the release's archive, has no cb_tests: the product targets are all it builds)
if(CB_ALL_TESTS)
add_executable(cb_tests ${CB_REPO}/shells/CodeBreaker.App/src/app/testing_main.cpp ${CB_ALL_TESTS} ${CB_MANIFEST})
cb_apply_flags(cb_tests)
target_compile_definitions(cb_tests PRIVATE CB_SOURCE_DIR="${CB_REPO}/src")
# the tests' own headers (<Component>/tests/include: test images, shared test helpers), seen by the tests only
file(GLOB CB_TEST_INCLUDES LIST_DIRECTORIES true "${CB_REPO}/*/*/tests/include")
target_include_directories(cb_tests PRIVATE ${CB_TEST_INCLUDES})
cb_unity(cb_tests "${CB_ALL_TESTS}")
# The test files themselves are compiled without optimization: the code they test is in the area libraries (/O2); a test body
# runs once, and the optimizer is most of what compiling it costs.
if(MSVC)
  target_compile_options(cb_tests PRIVATE /Od)
endif()
# The programs' allocator for small blocks: without it a quarter of a long test's time is the system heap's. (A library of its own: optimized.
# Which one: as in shells/CodeBreaker.)
if(WIN32)
  if(CMAKE_SIZEOF_VOID_P EQUAL 8)
    add_library(cb_tests_allocator OBJECT ${CB_REPO}/shells/CodeBreaker.App/src/app/Windows/allocator_main.cpp)
  else()
    add_library(cb_tests_allocator OBJECT ${CB_REPO}/shells/CodeBreaker.App/src/app/Windows/allocator32_main.cpp)
  endif()
  cb_apply_flags(cb_tests_allocator)
  target_sources(cb_tests PRIVATE $<TARGET_OBJECTS:cb_tests_allocator>)
endif()
# Every area library (cb_area records it in CB_AREAS), so a new area needs no edit here.
get_property(CB_ALL_AREAS GLOBAL PROPERTY CB_AREAS)
# ---- the libraries each library links to: A names B when code of A calls code B defines. The graph has no cycles, and GNU ld reads each library once,
# in order, so a call that makes one fails the Linux link: move the shared piece down, or invert the call. ----
target_link_libraries(cb_analyze PUBLIC cb_base cb_core cb_formats cb_jobs cb_knowledge cb_platforms cb_symbols)
target_link_libraries(cb_app PUBLIC cb_analyze cb_base cb_build cb_compare cb_conform cb_core cb_coverage cb_decompile cb_engine cb_exact cb_files cb_formats cb_invert cb_java cb_jobs cb_knowledge cb_naming cb_platforms cb_recompile cb_source cb_store cb_symbols cb_toolchain cb_translate cb_ui cb_verify cb_xna)
target_link_libraries(cb_base PUBLIC cb_core cb_database)
target_link_libraries(cb_cache PUBLIC cb_core cb_database)
target_link_libraries(cb_build_tools PUBLIC cb_assembler cb_core)
target_link_libraries(cb_assembler PUBLIC cb_core)
target_link_libraries(cb_knowledge_base PUBLIC cb_core cb_database)
target_link_libraries(cb_database PUBLIC cb_core cb_sqlite3)
target_link_libraries(cb_build PUBLIC cb_base cb_core cb_decompile cb_exact cb_formats cb_l2 cb_platforms cb_store cb_symbols cb_toolchain cb_translate)
target_link_libraries(cb_build_replay PUBLIC cb_build cb_core)
target_link_libraries(cb_compare PUBLIC cb_analyze cb_base cb_core cb_decompile cb_formats cb_jobs cb_knowledge cb_platforms cb_store)
target_link_libraries(cb_conform PUBLIC cb_base cb_build cb_core cb_dotnet_client cb_java cb_l2 cb_translate)
target_link_libraries(cb_coverage PUBLIC cb_base cb_core cb_engine cb_formats cb_platforms cb_store cb_verify)
target_link_libraries(cb_decompile PUBLIC cb_analyze cb_base cb_core cb_formats cb_knowledge cb_l2 cb_platforms cb_store cb_symbols cb_toolchain)
target_link_libraries(cb_decompile PUBLIC $<LINK_ONLY:cb_decompiler>)   # (decompile/capstone_provider: the SLEIGH reader behind the Capstone API; link only: its compile settings would change the precompiled header cb_core shares)
target_link_libraries(cb_decompiler PUBLIC cb_zlib)
target_link_libraries(cb_dotnet PUBLIC cb_core cb_formats cb_l2)
target_link_libraries(cb_dotnet_client PUBLIC cb_core cb_l2)   # (DotNet.dll itself is loaded when it is first asked, not linked)
target_link_libraries(cb_emulate PUBLIC cb_base cb_core cb_decompile cb_decompiler cb_formats cb_knowledge cb_platforms cb_symbols)
target_link_libraries(cb_engine PUBLIC cb_analyze cb_base cb_build cb_core cb_decompile cb_emulate cb_exact cb_formats cb_java cb_jobs cb_knowledge cb_l2 cb_naming cb_platforms cb_source cb_store cb_symbols cb_toolchain cb_translate cb_verify)
target_link_libraries(cb_exact PUBLIC cb_base cb_core cb_dosexec cb_formats cb_java cb_toolchain)
target_link_libraries(cb_files PUBLIC cb_core cb_formats cb_platforms)   # (Core.dll itself is loaded when it is first asked, not linked)
target_link_libraries(cb_formats PUBLIC cb_base cb_core cb_knowledge cb_xex cb_zlib ${CB_PROCESS_LIBS})   # (psapi: formats/capture reads a running process's module image)
target_link_libraries(cb_invert PUBLIC cb_base cb_build cb_core cb_decompile cb_exact cb_formats cb_knowledge cb_platforms cb_symbols cb_toolchain)
target_link_libraries(cb_java PUBLIC cb_base cb_core cb_decompile cb_formats cb_l2 cb_translate cb_zlib)
target_link_libraries(cb_jobs PUBLIC cb_core cb_knowledge)
target_link_libraries(cb_knowledge PUBLIC cb_base cb_core)
target_link_libraries(cb_l2 PUBLIC cb_core cb_pysupport)
target_link_libraries(cb_naming PUBLIC cb_analyze cb_base cb_build cb_compare cb_core cb_decompile cb_formats cb_knowledge cb_platforms cb_source cb_store cb_symbols cb_toolchain)
target_link_libraries(cb_platforms PUBLIC cb_base cb_core cb_formats)
target_link_libraries(cb_port PUBLIC cb_base cb_core cb_dosexec cb_store cb_translate cb_verify)
target_link_libraries(cb_recompile PUBLIC cb_base cb_core cb_decompile cb_decompiler cb_formats cb_platforms cb_store cb_symbols)
target_link_libraries(cb_sdk PUBLIC cb_base cb_conform cb_core cb_decompile cb_decompiler cb_engine cb_files cb_formats cb_l2 cb_source cb_store cb_translate cb_verify)
target_link_libraries(cb_source PUBLIC cb_analyze cb_base cb_build cb_compare cb_core cb_decompile cb_decompiler cb_emulate cb_exact cb_formats cb_jobs cb_knowledge cb_l2 cb_platforms cb_store cb_symbols cb_toolchain cb_translate)
target_link_libraries(cb_store PUBLIC cb_base cb_core cb_formats cb_knowledge)
target_link_libraries(cb_symbols PUBLIC cb_base cb_core cb_formats cb_knowledge cb_platforms cb_store)
target_link_libraries(cb_toolchain PUBLIC cb_base cb_core cb_formats cb_symbols)
target_link_libraries(cb_translate PUBLIC cb_base cb_core cb_l2 cb_pyfront cb_pysupport)
target_link_libraries(cb_ui PUBLIC cb_analyze cb_base cb_compare cb_core cb_coverage cb_decompile cb_engine cb_formats cb_java cb_knowledge cb_naming cb_platforms cb_source cb_store cb_symbols cb_verify)
target_link_libraries(cb_verify PUBLIC cb_base cb_build cb_core cb_decompile cb_emulate cb_formats cb_java cb_jobs cb_knowledge cb_l2 cb_platforms cb_source cb_store cb_symbols cb_toolchain cb_zlib)
target_link_libraries(cb_xna PUBLIC cb_base cb_core cb_decompile cb_dotnet_client cb_formats cb_store)

target_link_libraries(cb_tests PRIVATE ${CB_ALL_AREAS})

target_link_libraries(cb_tests PRIVATE cb_formats cb_core)
if(TARGET cb_build_replay)
  target_link_libraries(cb_tests PRIVATE cb_build_compare cb_build_replay)   # (the replay tests: the proof of x86cc and x86link, not in codebreaker)
endif()
endif()
# A running program cannot be overwritten but can be renamed: before codebreaker.exe and cb_tests.exe are linked, a running
# one is moved aside (cmake/ReplaceRunning.cmd), so a build never fails because the service or a test run holds it.
function(cb_replace_running target)
  if(WIN32)
    add_custom_command(TARGET ${target} PRE_LINK COMMAND cmd /c "${CB_ROOT}/ReplaceRunning.cmd" "$<TARGET_FILE:${target}>" VERBATIM)
  endif()
endfunction()
if(TARGET cb_tests)
  cb_replace_running(cb_tests)
  cb_copy_prebuilt_dlls(cb_tests)
endif()
# the kit's worker host (see above): the libraries every area links, and the DLLs next to it
add_executable(cb_lane_worker EXCLUDE_FROM_ALL ${CB_REPO}/subsystems/Engine/src/lane_worker_main.cpp)
cb_apply_flags(cb_lane_worker)
target_link_libraries(cb_lane_worker PRIVATE cb_engine cb_core)
cb_copy_prebuilt_dlls(cb_lane_worker)
# observe's worker host (engine/analysis/observe_worker_main.cpp): the program the tests of running a module's functions in worker processes start.
add_executable(cb_observe_worker EXCLUDE_FROM_ALL ${CB_REPO}/subsystems/Engine/src/analysis/observe_worker_main.cpp)
cb_apply_flags(cb_observe_worker)
target_link_libraries(cb_observe_worker PRIVATE cb_engine cb_core)
cb_copy_prebuilt_dlls(cb_observe_worker)
# cb_calls16 (engine/calls16_main.cpp): the calls of a finished 16-bit module beside the original's, without compiling it again; built on request.
add_executable(cb_calls16 EXCLUDE_FROM_ALL ${CB_REPO}/subsystems/Engine/src/calls16_main.cpp)
cb_apply_flags(cb_calls16)
target_link_libraries(cb_calls16 PRIVATE cb_engine cb_verify cb_decompile cb_core)
cb_copy_prebuilt_dlls(cb_calls16)
if(TARGET cb_tests)
  add_dependencies(cb_tests cb_run16 cb_worker_probe cb_fake_qemu cb_fake_decompiler cb_lane_worker cb_observe_worker decompiler pcodecheck)
endif()
if(NOT WIN32)
  # (the tests name these helper programs with .exe, as on Windows; an ELF file takes any name)
  foreach(helper cb_worker_probe cb_fake_qemu cb_fake_decompiler cb_lane_worker cb_observe_worker)
    if(TARGET ${helper})
      set_target_properties(${helper} PROPERTIES SUFFIX ".exe")
    endif()
  endforeach()
endif()

# The program itself, codebreaker.exe, is shells/CodeBreaker (<build folder>/Migrated/bin/<config>, the path every tool uses).
set(CB_PROGRAM_MANIFEST "")
if(CB_MANIFEST)
  get_filename_component(CB_PROGRAM_MANIFEST "${CB_MANIFEST}" ABSOLUTE)
endif()
foreach(name CB_REPO CB_ROOT CB_PREBUILT_LIBS CB_PROGRAM_MANIFEST)   # (what its CMakeLists.txt uses of this file)
  set(${name} "${${name}}" PARENT_SCOPE)
endforeach()

# exe_gate: runs the real codebreaker.exe on the command cases of tools/tests/exe_gate and compares goldens (tools\gate.cmd).
add_executable(cb_exe_gate EXCLUDE_FROM_ALL ${CB_REPO}/shells/CodeBreaker.App/src/app/Windows/exe_gate_main.cpp ${CB_REPO}/shells/CodeBreaker.App/src/app/gate_changed.cpp)
cb_apply_flags(cb_exe_gate)
target_link_libraries(cb_exe_gate PRIVATE cb_core)

enable_testing()
if(TARGET cb_tests)
  add_test(NAME cb_tests COMMAND cb_tests)
endif()
add_test(NAME build_tools.identity COMMAND "${CMAKE_COMMAND}" "-DSCRIPT=${CB_OWN_TOOLS_SOURCES}/tools/identity.cmake" "-DFOLDER=${CMAKE_BINARY_DIR}/identity_test"
  -P "${CB_REPO}/kernel/Core.BuildTools/tests/identity_test.cmake")

# cb_tests_<area>: one area's tests alone, built on request (Build.cmd msvc Release cb_tests_<name>). A change to one area needs
# only that area's library, what it links, and its own tests -- not every area's tests (40% of a full build) nor the
# tests of other areas. The merge check still builds and runs the whole cb_tests.
get_property(CB_AREAS_FOR_AREA_TESTS GLOBAL PROPERTY CB_AREAS)
foreach(lib IN LISTS CB_AREAS_FOR_AREA_TESTS)
  string(REGEX REPLACE "^cb_" "" area "${lib}")
  get_property(area_tests GLOBAL PROPERTY CB_AREA_TESTS_${area})
  if(NOT area_tests)
    continue()
  endif()
  add_executable(cb_tests_${area} EXCLUDE_FROM_ALL ${CB_REPO}/shells/CodeBreaker.App/src/app/testing_main.cpp ${area_tests} ${CB_MANIFEST})
  target_include_directories(cb_tests_${area} PRIVATE ${CB_TEST_INCLUDES})
  cb_apply_flags(cb_tests_${area})
  target_compile_definitions(cb_tests_${area} PRIVATE CB_SOURCE_DIR="${CB_REPO}/src")
  target_link_libraries(cb_tests_${area} PRIVATE ${lib} cb_engine cb_decompile cb_core)   # (testing_main installs the lane makers of cb_engine and the Capstone API's provider of cb_decompile)
  cb_copy_prebuilt_dlls(cb_tests_${area})
  if(area STREQUAL "jobs")
    add_dependencies(cb_tests_${area} cb_worker_probe)
  elseif(area STREQUAL "engine")
    add_dependencies(cb_tests_${area} cb_lane_worker)
  elseif(area STREQUAL "analyze")
    add_dependencies(cb_tests_${area} cb_observe_worker)
  elseif(area STREQUAL "verify")
    add_dependencies(cb_tests_${area} cb_fake_qemu)
  elseif(area STREQUAL "decompile")
    add_dependencies(cb_tests_${area} cb_fake_decompiler)
  endif()
endforeach()

# Windows libraries, linked by name so that every compiler links them (MSVC's #pragma comment(lib) is MSVC's alone).
target_link_libraries(cb_port PUBLIC ${CB_PROCESS_LIBS})
target_link_libraries(cb_ui PUBLIC ${CB_SOCKET_LIBS})

# The .NET port's work in progress (dotnet/**/*.cxx, tests *_test.cxx): built only where -DCB_DOTNET_WIP=ON (work/ilspy-port's private
# build), so a piece not yet finished never breaks another build. A finished piece is renamed .cpp and joins cb_area(dotnet) above.
option(CB_DOTNET_WIP "build the .NET port's work in progress (dotnet/**/*.cxx)" OFF)
if(CB_DOTNET_WIP)
  file(GLOB_RECURSE cb_dotnet_wip CONFIGURE_DEPENDS "${CB_REPO}/subsystems/DotNet/src/dotnet/*.cxx")
  set(cb_dotnet_wip_tests ${cb_dotnet_wip})
  list(FILTER cb_dotnet_wip EXCLUDE REGEX "_test\.cxx$")
  list(FILTER cb_dotnet_wip_tests INCLUDE REGEX "_test\.cxx$")
  # each its own object (not in a unity batch), so one can be compile-checked alone (work/ilspy-port/compile_obj.cmd)
  set_source_files_properties(${cb_dotnet_wip} ${cb_dotnet_wip_tests} PROPERTIES SKIP_UNITY_BUILD_INCLUSION ON)
  target_sources(cb_dotnet PRIVATE ${cb_dotnet_wip})
  if(TARGET cb_tests_dotnet)
    target_sources(cb_tests_dotnet PRIVATE ${cb_dotnet_wip_tests})
  endif()
endif()
