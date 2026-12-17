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

if(MSVC)
  add_compile_options(/W4 /permissive- /utf-8 /Zc:__cplusplus /EHsc)
  if(CB_WARNINGS_AS_ERRORS)
    add_compile_options(/WX)
  endif()
else()
  add_compile_options(-Wall -Wextra -Wpedantic)
  if(CB_WARNINGS_AS_ERRORS)
    add_compile_options(-Werror)
  endif()
endif()

# Every binary of a configuration in one folder, so a test finds the DLLs it loads.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")
