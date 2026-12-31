# tests/identity_test.cmake -- the identity of CodeBreaker's own tools (src/build/tools/identity.cmake) is that of the text of their sources: the line ends of
# the checkout do not change it, and every change of the text does.
#
#     cmake -DSCRIPT=<identity.cmake> -DFOLDER=<a folder of the test's own> -P identity_test.cmake
set(source "Core.BuildTools/src/build/front/a.cpp")

# The three identities of a tree whose compiler is one file with `content`.
function(identities_of out name content)
  set(kernel "${FOLDER}/${name}")
  file(APPEND "${kernel}/Core.BuildTools/src/build/link/b.cpp" "")
  file(APPEND "${kernel}/Core.Assembler/src/c.cpp" "")
  file(CONFIGURE OUTPUT "${kernel}/${source}" CONTENT "${content}" @ONLY NEWLINE_STYLE ${ARGN})
  execute_process(COMMAND "${CMAKE_COMMAND}" "-DKERNEL=${kernel}" "-DOUT=${kernel}/identity.hpp" -P "${SCRIPT}" RESULT_VARIABLE failed)
  if(failed)
    message(FATAL_ERROR "${name}: identity.cmake failed")
  endif()
  file(READ "${kernel}/identity.hpp" header)
  set(${out} "${header}" PARENT_SCOPE)
  file(SIZE "${kernel}/${source}" size)
  set(${out}_size "${size}" PARENT_SCOPE)
endfunction()

file(REMOVE_RECURSE "${FOLDER}")
set(content "// one; [two]\nint a = 1;\n\nconst char* b = \"\\\\\";\n")
identities_of(unix unix "${content}" UNIX)
identities_of(dos dos "${content}" DOS)
identities_of(changed changed "${content}\n" UNIX)
file(REMOVE_RECURSE "${FOLDER}")

if(unix_size EQUAL dos_size)
  message(FATAL_ERROR "the two trees have the same line ends: nothing is tested")
endif()
if(NOT unix STREQUAL dos)
  message(FATAL_ERROR "the line ends of the sources change the identity:\n${unix}\n${dos}")
endif()
if(unix STREQUAL changed)
  message(FATAL_ERROR "a changed source has the same identity")
endif()
