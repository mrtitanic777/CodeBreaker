# The compiler settings every component shares: C++20, the Release and Checked configurations, warnings, and where
# binaries go. No component sets its own.
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_VISIBILITY_PRESET hidden)
set(CMAKE_C_VISIBILITY_PRESET hidden)
set(CMAKE_VISIBILITY_INLINES_HIDDEN ON)
# One C runtime for every target, the static one: the migrated code was always built with it, and a component that
# links the migrated code (the SDK over the processors) must match it. Binaries meet only through C interfaces, so
# each DLL keeping its own runtime shares nothing that one allocates and another frees.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

if(MINGW)
  # The same for MinGW, whose C++ runtime is otherwise three DLLs a computer does not have.
  add_link_options(-static $<$<CONFIG:Release>:-s>)   # (-s: no symbol table, which is most of the file)
  # A thread's thread_local objects destroyed before their memory is freed (the file says what goes wrong without it), in every
  # program and DLL: -u takes the object out of the library wherever it stands on the command line.
  add_library(cb_mingw_thread_exit STATIC "${CMAKE_CURRENT_LIST_DIR}/MinGwThreadExit.cpp")
  add_link_options(LINKER:--wrap=__cxa_thread_atexit "LINKER:-u,$<IF:$<EQUAL:${CMAKE_SIZEOF_VOID_P},4>,_,>__wrap___cxa_thread_atexit")
  link_libraries(cb_mingw_thread_exit)
  if(CMAKE_SIZEOF_VOID_P EQUAL 4)
    # A path that starts with \\?\ asked about in a way Windows XP answers too (the file says what goes wrong without it).
    add_library(cb_mingw_long_path_stat STATIC "${CMAKE_CURRENT_LIST_DIR}/MinGwLongPathStat.cpp")
    add_link_options(LINKER:--wrap=_imp___wstat64 LINKER:-u,___wrap__imp___wstat64)
    link_libraries(cb_mingw_long_path_stat)
    add_compile_definitions(PSAPI_VERSION=1)   # (psapi.dll's functions, not kernel32.dll's, which Windows XP does not have)
    # In the flags, not add_compile_options, which cmake/CMakeLists.txt empties for the code it builds. Floating point as the 64-bit program
    # computes it, not in the x87 unit's 80 bits (a Pentium 4 or later); the stack realigned, since Windows calls back with one
    # aligned to 4 bytes and SSE instructions need 16.
    string(APPEND CMAKE_C_FLAGS " -msse2 -mfpmath=sse -mstackrealign")
    string(APPEND CMAKE_CXX_FLAGS " -msse2 -mfpmath=sse -mstackrealign")
    add_link_options(-Wl,--large-address-aware)   # (a 32-bit program gets 4 GB of addresses on 64-bit Windows, not 2)
  endif()
endif()

# __FILE__, which the programs' error reports name, without the folder this computer keeps the sources in: "kernel/Runtime/src/fs.cpp".
# (In the flags, as above.)
foreach(language C CXX)
  if(MSVC)
    file(TO_NATIVE_PATH "${CMAKE_SOURCE_DIR}" cb_native_root)
    string(APPEND CMAKE_${language}_FLAGS " /d1trimfile:\"${cb_native_root}\\\\\"")
  else()
    string(APPEND CMAKE_${language}_FLAGS " \"-fmacro-prefix-map=${CMAKE_SOURCE_DIR}/=\"")
  endif()
endforeach()

# Checked = Release's optimizer with assertions and CB_CHECKED=1.
if(MSVC)
  set(cb_checked_flags "/O2 /Zi /DCB_CHECKED=1")
else()
  set(cb_checked_flags "-O2 -g -DCB_CHECKED=1")
endif()
set(CMAKE_C_FLAGS_CHECKED "${cb_checked_flags}" CACHE STRING "C flags of the Checked configuration")
set(CMAKE_CXX_FLAGS_CHECKED "${cb_checked_flags}" CACHE STRING "C++ flags of the Checked configuration")
foreach(kind EXE SHARED STATIC MODULE)
  set(CMAKE_${kind}_LINKER_FLAGS_CHECKED "${CMAKE_${kind}_LINKER_FLAGS_RELEASE}" CACHE STRING
      "${kind} linker flags of the Checked configuration")
endforeach()

# The language every target is compiled in; the warnings are for the system's own components (cb_component), not
# for the migrated code, which cmake/Build.cmake builds with the flags it always had.
if(MSVC)
  add_compile_options(/permissive- /utf-8 /Zc:__cplusplus /EHsc)
  set(CB_STRICT_WARNINGS /W4)
  if(CB_WARNINGS_AS_ERRORS)
    list(APPEND CB_STRICT_WARNINGS /WX)
  endif()
else()
  set(CB_STRICT_WARNINGS -Wall -Wextra -Wpedantic)
  if(CB_WARNINGS_AS_ERRORS)
    list(APPEND CB_STRICT_WARNINGS -Werror -Wno-error=array-bounds)   # (GCC 16 sees an overrun in std::vector::resize that is not there)
  endif()
endif()
function(cb_strict_warnings target)
  target_compile_options(${target} PRIVATE ${CB_STRICT_WARNINGS})
endfunction()

# Every binary of a configuration in one folder, so a test finds the DLLs it loads.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")
