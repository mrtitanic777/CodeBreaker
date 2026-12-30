# The live client: the ports' own Xbox LIVE replacement. Off unless a server is named; the server itself is not part of CodeBreaker.
#
# Use from a runtime's CMakeLists.txt:
#   include("<runtime>/system/live/live.cmake")
#   target_sources(<runtime> PRIVATE ${X360_LIVE_SOURCES})
#   target_include_directories(<runtime> PRIVATE ${X360_LIVE_INCLUDE_DIRS})
#   target_link_libraries(<runtime> PRIVATE ws2_32)
# The sources compile as part of the runtime's target and log through its "log.h". Headers: "live/<name>.h".

# nlohmann/json: CodeBreaker's copy (thirdparty/Bundled/nlohmann, NOTICE)
if (X360_CODEBREAKER) # x360.cmake's: a converted project's runtime can be a copy outside CodeBreaker's folder
    set(X360_LIVE_THIRD_PARTY "${X360_CODEBREAKER}/thirdparty/Bundled")
else()
    get_filename_component(X360_LIVE_THIRD_PARTY "${CMAKE_CURRENT_LIST_DIR}/../../../../../../../thirdparty/Bundled" ABSOLUTE)
endif()
set(X360_LIVE_INCLUDE_DIRS "${CMAKE_CURRENT_LIST_DIR}" "${X360_LIVE_THIRD_PARTY}")
file(GLOB X360_LIVE_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_LIST_DIR}/live/*.cpp")
