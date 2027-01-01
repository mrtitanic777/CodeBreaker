# decompile/engine: CodeBreaker's decompiler engine -- decompiler.cc and pcodecheck.cc (ours) around the decompiler core
# in core/ (C++, Apache-2.0 -- see core/LICENSE and core/NOTICE; CodeBreaker's fork, docs/design/decompiler-fork.md), and the
# language files in languages/. Part of src's one build (included from cb/CMakeLists.txt):
#
#   cb_decompiler      the core, a static library
#   decompiler.exe     a module's description in, each function's C out (cb::decompile starts it)
#   pcodecheck.exe     one instruction's p-code run from a given state (cb::emulate::pcode starts it)
#   sleigh.exe         the SLEIGH compiler: languages/src/*.slaspec -> languages/*.sla (built on request)
#
# The programs are built beside codebreaker.exe and cb_tests.exe (the build's bin folder), which is where cb looks for
# them. Compiled as it is, under its own flags (not /W4 /WX).
set(DECOMPILER_DIR "${CMAKE_CURRENT_LIST_DIR}")
file(GLOB CB_DECOMPILER_ALL CONFIGURE_DEPENDS "${DECOMPILER_DIR}/core/cpp/*.cc")
# Not part of the library: the SLEIGH compiler (its own program, below).
set(CB_DECOMPILER_SKIP slgh_compile slghparse slghscan)
set(CB_DECOMPILER_SOURCES "")
foreach(f ${CB_DECOMPILER_ALL})
  get_filename_component(n ${f} NAME_WE)
  if(NOT n IN_LIST CB_DECOMPILER_SKIP)
    list(APPEND CB_DECOMPILER_SOURCES ${f})
  endif()
endforeach()

list(APPEND CB_DECOMPILER_SOURCES "${DECOMPILER_DIR}/sleigh_reader.cc")   # (ours: the SLEIGH translator as CodeBreaker's one instruction reader)
list(APPEND CB_DECOMPILER_SOURCES "${DECOMPILER_DIR}/sleigh_compiled.cc")   # (ours: the reader's tables, made from a description when it is loaded)
list(APPEND CB_DECOMPILER_SOURCES "${DECOMPILER_DIR}/capstone_x86.cc")   # (ours: the reader printing x86 as Capstone does, for the Capstone API's callers)
list(APPEND CB_DECOMPILER_SOURCES "${DECOMPILER_DIR}/capstone_risc.cc" "${DECOMPILER_DIR}/capstone_ppc.cc" "${DECOMPILER_DIR}/capstone_arm.cc" "${DECOMPILER_DIR}/capstone_a64.cc")   # (ours: PowerPC, ARM, Thumb and AArch64 printed as Capstone does)
list(APPEND CB_DECOMPILER_SOURCES "${DECOMPILER_DIR}/sleigh_assembler.cc")   # (ours: the inverse of the reader, CodeBreaker's one assembler engine)
list(APPEND CB_DECOMPILER_SOURCES "${DECOMPILER_DIR}/pcode_emulator.cc")   # (ours: CodeBreaker's one emulator, a p-code interpreter that runs any SLEIGH description)
add_library(cb_decompiler STATIC ${CB_DECOMPILER_SOURCES})
set_target_properties(cb_decompiler PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
target_include_directories(cb_decompiler PUBLIC ${CB_AREA_ROOTS})   # (its headers by their path under src/: decompile/engine/core/cpp/...)
target_include_directories(cb_decompiler PRIVATE "${CB_THIRD_PARTY}/include")   # (capstone_x86.cc: capstone.h's records)
target_compile_definitions(cb_decompiler PUBLIC NO_GZIP _CRT_SECURE_NO_WARNINGS)
if(WIN32)
  target_compile_definitions(cb_decompiler PUBLIC _WINDOWS WINDOWS)
endif()
# The engine optimized by a record of itself at work. CB_ENGINE_PROFILE=learn: a build that writes down what runs (into
# CB_ENGINE_PROFILE_FOLDER); =use: one that is compiled by that record. What it answers is the same; tools/Scripts/src/speed/tuned_engine.sh does both.
set(CB_ENGINE_PROFILE "" CACHE STRING "learn or use: the decompiler engine's profile (GCC); empty: neither")
set(CB_ENGINE_PROFILE_FOLDER "${CMAKE_BINARY_DIR}/engine-profile" CACHE PATH "Where the engine's profile is")
set(cb_engine_profile_flags "")
if(CB_ENGINE_PROFILE STREQUAL "learn")
  set(cb_engine_profile_flags -fprofile-generate -fprofile-update=atomic "-fprofile-dir=${CB_ENGINE_PROFILE_FOLDER}")
elseif(CB_ENGINE_PROFILE STREQUAL "use")
  # (partial training: what the record never saw is compiled as ever, not for size)
  set(cb_engine_profile_flags "-fprofile-use=${CB_ENGINE_PROFILE_FOLDER}" -fprofile-partial-training -Wno-missing-profile -Wno-coverage-mismatch)
endif()
target_compile_options(cb_decompiler PRIVATE ${cb_engine_profile_flags})
target_link_libraries(cb_decompiler PUBLIC cb_zlib $<LINK_ONLY:cb_core>)   # (the zlib of third_party/zlib; core/data_file.hpp, link only: the engine has its own flags)
if(MSVC)
  target_compile_options(cb_decompiler PRIVATE /w /EHsc /bigobj)
else()
  target_compile_options(cb_decompiler PRIVATE ${CB_FLAGS_QUIET})
endif()

# The programs. The core registers its printers and architectures through static objects, so the whole library is linked
# into each (a linker that pulls only referenced members would drop them).
# The session (an opened program and its analyses) and the governor (memory and time limits; it replaces operator new), for the two
# binaries that run the engine: decompiler.exe and Core.dll.
# governor_memory.cc is that operator new; the one CodeBreaker.exe, which links the session and the programs' own code too, has its own.
add_library(cb_decompiler_session OBJECT "${DECOMPILER_DIR}/session.cc" "${DECOMPILER_DIR}/governor.cc")
add_library(cb_decompiler_memory OBJECT "${DECOMPILER_DIR}/governor_memory.cc")
add_library(cb_decompiler_programs OBJECT "${DECOMPILER_DIR}/decompiler.cc" "${DECOMPILER_DIR}/pcodecheck.cc")
set_target_properties(cb_decompiler_session cb_decompiler_memory cb_decompiler_programs PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_executable(decompiler "${DECOMPILER_DIR}/decompiler_main.cc" "${DECOMPILER_DIR}/decompiler.cc" $<TARGET_OBJECTS:cb_decompiler_session> $<TARGET_OBJECTS:cb_decompiler_memory>)
add_executable(pcodecheck "${DECOMPILER_DIR}/pcodecheck_main.cc" "${DECOMPILER_DIR}/pcodecheck.cc")
add_executable(sleigh EXCLUDE_FROM_ALL "${DECOMPILER_DIR}/core/cpp/slgh_compile.cc" "${DECOMPILER_DIR}/core/cpp/slghparse.cc"
               "${DECOMPILER_DIR}/core/cpp/slghscan.cc")
target_compile_options(cb_decompiler_session PRIVATE ${cb_engine_profile_flags})
target_compile_options(cb_decompiler_memory PRIVATE ${cb_engine_profile_flags})
foreach(t cb_decompiler_session cb_decompiler_memory cb_decompiler_programs decompiler pcodecheck sleigh)
  set_target_properties(${t} PROPERTIES CXX_STANDARD 17 MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  target_include_directories(${t} PRIVATE ${CB_AREA_ROOTS})   # (elsewhere the library is linked by flags, which carry no includes)
  if(MSVC)
    target_compile_options(${t} PRIVATE /EHsc /bigobj /w)
  else()
    target_compile_options(${t} PRIVATE ${CB_FLAGS_QUIET})
  endif()
endforeach()
if(MINGW)
  # governor.cc replaces the global operator new/delete (the memory governor: each block carries a size header). MinGW's
  # libstdc++ is a DLL by default, whose own operator new serves what the library allocates (std::getline growing a string)
  # while the program's operator delete frees it with the header removed: a corrupted heap. The static library takes the
  # program's operators in its place.
  target_link_options(decompiler PRIVATE -static-libstdc++ -static-libgcc)
endif()
target_link_libraries(sleigh PRIVATE cb_decompiler)
# The assembler's round-trip metric on real code (not a test of the suite): sleigh_asmcheck <file.sla> <binary> <offset> <base> <count> [ctx=val ...]
add_executable(sleigh_asmcheck EXCLUDE_FROM_ALL "${DECOMPILER_DIR}/sleigh_asmcheck.cc")
set_target_properties(sleigh_asmcheck PROPERTIES CXX_STANDARD 17 MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
target_include_directories(sleigh_asmcheck PRIVATE ${CB_AREA_ROOTS})
if(MSVC)
  target_compile_options(sleigh_asmcheck PRIVATE /EHsc /bigobj /w)
else()
  target_compile_options(sleigh_asmcheck PRIVATE ${CB_FLAGS_QUIET})
endif()
target_link_libraries(sleigh_asmcheck PRIVATE cb_decompiler)
# The one emulator's check: pcode_emucheck run <file.sla> <binary> <base> <entry> <steps>; pcode_emucheck unicorn <x86.sla> <16|32> <binary> <steps>
add_executable(pcode_emucheck EXCLUDE_FROM_ALL "${DECOMPILER_DIR}/pcode_emucheck.cc")
set_target_properties(pcode_emucheck PROPERTIES CXX_STANDARD 20 MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
target_include_directories(pcode_emucheck PRIVATE ${CB_AREA_ROOTS} "${CB_THIRD_PARTY}/include")
if(MSVC)
  target_compile_options(pcode_emucheck PRIVATE /EHsc /bigobj /w)
else()
  target_compile_options(pcode_emucheck PRIVATE ${CB_FLAGS_QUIET})
endif()
target_link_libraries(pcode_emucheck PRIVATE cb_decompiler cb_core)   # (cb_core: the one Unicorn binding, core/unicorn_api.hpp)
foreach(t cb_decompiler_session cb_decompiler_memory cb_decompiler_programs)
  target_link_libraries(${t} PRIVATE cb_decompiler)   # (its definitions and folders: an object library links nothing itself)
endforeach()
foreach(t decompiler pcodecheck)
  if(MSVC)
    target_link_libraries(${t} PRIVATE cb_decompiler)
    target_link_options(${t} PRIVATE "/WHOLEARCHIVE:$<TARGET_FILE:cb_decompiler>")   # (a path: lld-link takes no bare name)
  else()
    target_link_libraries(${t} PRIVATE -Wl,--whole-archive cb_decompiler -Wl,--no-whole-archive cb_zlib)
  endif()
endforeach()
target_link_libraries(decompiler PRIVATE $<LINK_ONLY:cb_core>)   # (governor.cc: core/process_memory.hpp, core/crash_trace.hpp; link only: the engine has its own flags)
