# CodeBreaker as a system: the top of the build. Every component is one target named for its binary (Core.dll,
# CodeBreaker.exe ...), each buildable alone; RuleCheck runs before any component builds (RULES.md).
cmake_minimum_required(VERSION 3.21)

set(CMAKE_CONFIGURATION_TYPES "Release;Checked" CACHE STRING "The configurations: Release, and Checked (asserts on)")
if(NOT CMAKE_CONFIGURATION_TYPES AND NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

project(CodeBreakerSystem VERSION 0.1.0 LANGUAGES C CXX)

if(MINGW)   # (else windres runs the preprocessor through cmd.exe, whose command line ends at 8191 characters)
  string(APPEND CMAKE_RC_FLAGS " --use-temp-file")
endif()

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_BINARY_DIR OR NOT CMAKE_BINARY_DIR MATCHES "/build(/|$)")
  message(FATAL_ERROR "Build output goes to build/<name> (rule 13): cmake -S . -B build/<name>")
endif()

option(CB_RULECHECK "Run RuleCheck before every component builds" ON)
option(CB_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" ON)

include(cmake/CbBuildSettings.cmake)
include(cmake/CbComponent.cmake)

enable_testing()

# Build tools first: RuleCheck checks the rules and writes INDEX.md and index.json.
add_subdirectory(tools/RuleCheck)
if(CB_RULECHECK)
  add_custom_target(RuleCheck.Run
    COMMAND RuleCheck.exe --root "${CMAKE_CURRENT_SOURCE_DIR}" --write-index
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    COMMENT "RuleCheck: RULES.md"
    VERBATIM)
  add_test(NAME RuleCheck.Index COMMAND RuleCheck.exe --root "${CMAKE_CURRENT_SOURCE_DIR}" --check-index)
endif()

# The code that was CodeBreaker's src/ (docs/history.md): its components, and the build that makes them
# (cmake/Build.cmake). The kernel's decompiler engine is one of them.
option(CB_MIGRATED "Build the components migrated from CodeBreaker's src/ (all of CodeBreaker's code: on)" ON)

# The layers, lowest first.
add_subdirectory(kernel/Platform)
add_subdirectory(kernel/Discovery)
add_subdirectory(shells/CodeBreaker.Start)
add_subdirectory(kernel/Core)
add_subdirectory(sdk/CodeBreaker)

if(CB_MIGRATED AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/cmake/Components.cmake")
  include(cmake/Components.cmake)
  add_subdirectory(cmake)
  add_subdirectory(shells/Judge)
  add_subdirectory(shells/Worker)
  add_subdirectory(shells/CodeBreaker)   # the program: over all of the above
  add_subdirectory(shells/CodeBreaker.One)   # and the same with all of it in one file
endif()
