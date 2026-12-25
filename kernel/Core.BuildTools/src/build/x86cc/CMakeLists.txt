# cb_wcc_i86, cb_wcc_386: OpenWatcom's C compilers, wcc (16-bit x86 code) and wcc386 (32-bit), built from their own source as
# libraries of codebreaker.exe (docs/design/architecture.md, "Built-in engines", the route x86link took: the source first, identical by
# construction, then made CodeBreaker's over time). The files were copied from OpenWatcom (each at its path under its
# bld/: the objects of wccd.dll / wccd386.dll, from their link maps) and each target's generated headers into generated/<t>/,
# with cbnames.h, written at configure time from generated/common/cbnames.txt (cbnames.cmake): every global of that compiler
# renamed wcci86_* / wcc386_*, force-included, so both compilers and wlink link into one program. The include folders and defines are OpenWatcom's own build's for an NT x64 host (cc/master.mif,
# cg/mif/rules.mif, cg/intel/master.mif, build/mif/local.mif): the front end's, the code generator's, and those of the
# libraries both use (cfloat, dwarf/dw, owl).
set(X "${CMAKE_CURRENT_LIST_DIR}")
set(CB_WCC_ROOT "${X}")
include("${X}/cbnames.cmake")
set(CB_WCC_DEFINES
  _BLDVER=1300 _CYEAR=2026 _BETAVER NDEBUG __FLAT__ _CRT_SECURE_NO_WARNINGS _CRT_NONSTDC_NO_WARNINGS _STATIC_CPPLIB __NT__
  WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0601 $<IF:$<EQUAL:${CMAKE_SIZEOF_VOID_P},8>,__NT_X64__,__NT_386__>)

function(cb_wcc target t prefix)
  set(X "${CB_WCC_ROOT}")
  file(STRINGS "${X}/generated/${t}/sources.txt" rel_sources)
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${X}/generated/${t}/sources.txt")
  set(sources "")
  foreach(rel IN LISTS rel_sources)
    list(APPEND sources "${X}/${rel}")
  endforeach()
  set(names "${CMAKE_CURRENT_BINARY_DIR}/cbnames.h")
  if(t STREQUAL "i86")
    set(dll wccd.dll)
  else()
    set(dll wccd386.dll)
  endif()
  cb_wcc_names(${t} ${prefix} ${dll} "${names}")
  add_library(${target} STATIC ${sources})
  set_target_properties(${target} PROPERTIES LINKER_LANGUAGE CXX CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  target_compile_definitions(${target} PRIVATE ${CB_WCC_DEFINES})
  if(MSVC)
    target_compile_options(${target} PRIVATE /W0 /utf-8 /permissive- "/FI${names}" "/FI${X}/comp_cfg/h/cbcxx.h")
  else()
    # (__SEH__: MinGW's x64 GCC defines it; MSVC and the C build never did, and front/output/cgen.cpp's try-block code is under it)
    target_compile_options(${target} PRIVATE -w -U__SEH__ "SHELL:-include ${names}" "SHELL:-include ${X}/comp_cfg/h/cbcxx.h")
  endif()
  # the front end: front, the inline assembler (asm), support (cc/master.mif)
  set(front "${X}/generated/${t}" "${X}/generated/common" "${X}/front/target/${t}" "${X}/front/declare" "${X}/front/diagnostics" "${X}/front/driver" "${X}/front/expr" "${X}/front/memory" "${X}/front/output" "${X}/front/pragma" "${X}/front/precompiled" "${X}/front/preprocess" "${X}/front/scan" "${X}/front/stmt" "${X}/codegen/x86/${t}" "${X}/codegen/x86/shared" "${X}/codegen/x86/x87" "${X}/codegen/analysis" "${X}/codegen/base" "${X}/codegen/debuginfo" "${X}/codegen/interface" "${X}/codegen/ir" "${X}/codegen/object" "${X}/codegen/optimize" "${X}/codegen/peephole" "${X}/codegen/regalloc" "${X}/codegen/schedule" "${X}/codegen/select" "${X}/codegen/support" "${X}/codegen/tree" "${X}/asm"
            "${X}/owl" "${X}/dwarf" "${X}/comp_cfg/h" "${X}/front/shared" "${X}/support" "${X}/run" ${CB_AREA_ROOTS})
  # the code generator (cg/mif/rules.mif, cg/intel/master.mif)
  set(back "${X}/generated/${t}" "${X}/generated/common" "${X}/codegen/x86/${t}" "${X}/codegen/x86/shared" "${X}/codegen/x86/x87" "${X}/owl" "${X}/codegen/analysis" "${X}/codegen/base" "${X}/codegen/debuginfo" "${X}/codegen/interface" "${X}/codegen/ir" "${X}/codegen/object" "${X}/codegen/optimize" "${X}/codegen/peephole" "${X}/codegen/regalloc" "${X}/codegen/schedule" "${X}/codegen/select" "${X}/codegen/support" "${X}/codegen/tree" "${X}/cfloat" "${X}/dwarf"
           "${X}/comp_cfg/h" "${X}/support" "${X}/run" ${CB_AREA_ROOTS})
  if(NOT WIN32)   # (build/host/Posix/host_library.hpp, by its path under src/)
    list(APPEND front "${CB_REPO}/kernel/Core.BuildTools/src")
    list(APPEND back "${CB_REPO}/kernel/Core.BuildTools/src")
  endif()
  foreach(src IN LISTS sources)
    if(src MATCHES "/build/x86cc/(codegen|cfloat|dwarf|owl)/")
      set_property(SOURCE "${src}" TARGET_DIRECTORY ${target} PROPERTY INCLUDE_DIRECTORIES ${back})
    else()
      set_property(SOURCE "${src}" TARGET_DIRECTORY ${target} PROPERTY INCLUDE_DIRECTORIES ${front})
    endif()
  endforeach()
  set_property(SOURCE "${X}/front/diagnostics/cmsg.cpp" TARGET_DIRECTORY ${target} APPEND PROPERTY COMPILE_DEFINITIONS __msg_file_prefix=${prefix})
  if(MSVC)
    set_property(SOURCE "${X}/front/shared/intlload.cpp" TARGET_DIRECTORY ${target} APPEND PROPERTY COMPILE_OPTIONS "/FI${X}/front/driver/fesupp.h")
  else()
    set_property(SOURCE "${X}/front/shared/intlload.cpp" TARGET_DIRECTORY ${target} APPEND PROPERTY COMPILE_OPTIONS "-include${X}/front/driver/fesupp.h")
  endif()
endfunction()

# each in a folder of its own: a source's properties (its include folders) belong to the folder its target is made in, and
# the two compilers build the same files for different targets (cg/intel/<t>/h/deftarg.h picks the cpu)
add_subdirectory(targets/i86)
add_subdirectory(targets/386)
