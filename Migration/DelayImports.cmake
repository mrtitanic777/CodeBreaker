# The functions a 32-bit program may only bind when it calls them, so that it starts on every Windows from XP on. A program bound to a
# function its Windows does not have is not started at all; one that never gets to the call is fine. MSVC has /DELAYLOAD for whole
# DLLs; MinGW makes a delay-loading import library of its own import library, here also for a part of a DLL.
#
# cb_delay_import(<target> <library> [<function> ...]): an interface target that stands for lib<library>.a, all of it or only the
# functions named (list it before the library itself, which has the rest). On any other compiler it is the library.
function(cb_delay_import target library)
  add_library(${target} INTERFACE)
  if(NOT MINGW OR NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
    target_link_libraries(${target} INTERFACE ${library})
    return()
  endif()
  execute_process(COMMAND ${CMAKE_CXX_COMPILER} -print-file-name=lib${library}.a OUTPUT_VARIABLE original
                  OUTPUT_STRIP_TRAILING_WHITESPACE)
  execute_process(COMMAND ${CMAKE_NM} ${original} OUTPUT_VARIABLE symbols ERROR_QUIET)
  # "00000000 T _GetDpiForWindow@4": the name without C's underscore, with the size of its arguments
  string(REGEX MATCHALL " T _[A-Za-z0-9_]+@[0-9]+" found "${symbols}")
  set(exports "")
  set(wanted "")
  foreach(symbol IN LISTS found)
    string(REGEX REPLACE "^ T _" "" symbol "${symbol}")
    string(REGEX REPLACE "@[0-9]+$" "" name "${symbol}")
    if(NOT ARGN OR name IN_LIST ARGN)
      string(APPEND exports "${symbol}\n")
      list(APPEND wanted "LINKER:-u,__imp__${symbol}")   # (taken from here even when only the C++ runtime calls it, which is linked last)
    endif()
  endforeach()
  if(exports STREQUAL "")
    message(FATAL_ERROR "cb_delay_import: ${original} has none of the functions asked for: ${ARGN}")
  endif()
  set(folder "${CMAKE_BINARY_DIR}/delay")
  file(MAKE_DIRECTORY "${folder}")
  file(WRITE "${folder}/${target}.def" "LIBRARY \"${library}.dll\"\nEXPORTS\n${exports}")
  execute_process(COMMAND ${CMAKE_DLLTOOL} -k -d "${folder}/${target}.def" -y "${folder}/lib${target}.a" RESULT_VARIABLE code)
  if(NOT code EQUAL 0)
    message(FATAL_ERROR "cb_delay_import: dlltool failed on ${target}.def")
  endif()
  target_link_libraries(${target} INTERFACE "${folder}/lib${target}.a" delayimp)
  if(ARGN)
    target_link_options(${target} INTERFACE ${wanted})
  endif()
endfunction()
