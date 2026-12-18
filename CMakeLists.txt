# CodeBreaker as a system: the top of the build. Every component is one target named for its binary (Core.dll,
# CodeBreaker.exe ...), each buildable alone; RuleCheck runs before any component builds (RULES.md).
cmake_minimum_required(VERSION 3.21)

set(CMAKE_CONFIGURATION_TYPES "Release;Checked" CACHE STRING "The configurations: Release, and Checked (asserts on)")
if(NOT CMAKE_CONFIGURATION_TYPES AND NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

project(CodeBreakerSystem VERSION 0.1.0 LANGUAGES C CXX)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_BINARY_DIR OR NOT CMAKE_BINARY_DIR MATCHES "/build(/|$)")
  message(FATAL_ERROR "Build output goes to build/<name> (rule 13): cmake -S . -B build/<name>")
endif()

option(CB_RULECHECK "Run RuleCheck before every component builds" ON)
option(CB_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" ON)

include(CMake/CbBuildSettings.cmake)
include(CMake/CbComponent.cmake)

enable_testing()

# Build tools first: RuleCheck checks the rules and writes INDEX.md and index.json.
add_subdirectory(Tools/RuleCheck)
if(CB_RULECHECK)
  add_custom_target(RuleCheck.Run
    COMMAND RuleCheck.exe --root "${CMAKE_CURRENT_SOURCE_DIR}" --write-index
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    COMMENT "RuleCheck: RULES.md"
    VERBATIM)
  add_test(NAME RuleCheck.Index COMMAND RuleCheck.exe --root "${CMAKE_CURRENT_SOURCE_DIR}" --check-index)
endif()

# The layers, lowest first.
add_subdirectory(Kernel/Platform)
add_subdirectory(Kernel/Core)
add_subdirectory(Sdk/CodeBreaker)
add_subdirectory(Shells/CodeBreaker)

# The old CodeBreaker src/, moved here as it was (docs/MIGRATION.md, stage 1): its components, and the build that makes
# them (Migration/Build.cmake, written by Migration/Migrate.py). Off until the move builds whole.
option(CB_MIGRATED "Build the components migrated from CodeBreaker's src/" OFF)
if(CB_MIGRATED AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/Migration/Components.cmake")
  include(Migration/Components.cmake)
  add_subdirectory(Migration)
  # the format drivers read with the migrated readers (Formats.Windows), so they come with them
  add_subdirectory(Drivers/Formats.NE)
  add_subdirectory(Drivers/Formats.PE)
endif()
