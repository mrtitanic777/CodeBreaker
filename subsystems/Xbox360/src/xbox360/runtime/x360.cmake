# CodeBreaker's Xbox 360 runtime: builds a recompiled title into a Windows program.
#
#   include(<CodeBreaker>/subsystems/Xbox360/src/xbox360/runtime/x360.cmake)
#   x360_title(<target> <recompiled library dir> <module_info.cpp>)
#
# X360_CODEBREAKER (CodeBreaker's folder: SIMDe, the XEX reader and the console's export names are read from it) is the
# checkout this file is in unless set. The runtime is a DLL (runtime_lib/CMakeLists.txt): ready-made in prebuilt/<march>/ in a
# download; built once in X360_BUILD_ROOT (default <CodeBreaker>/build/x360-runtime) in a checkout.
# X360_CONTRACT is the runtime contract version this runtime follows (docs/xbox360/runtime.md, 1.5).
#
# The library dir holds the recompiler's output for the title (ppc_*.cpp, ppc_config.h, ppc_context.h,
# ppc_func_mapping.cpp); module_info.cpp describes it to the runtime (modules.h: g_titleModule). The program is the
# title and title_start.cpp; beside it lies Xbox360.dll, the runtime (src: kernel, XAM, GPU, audio, input, file system; system:
# the system UI and its formats). Clang is required (clang-cl on Windows): the generated code uses its builtins.

if (NOT CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
    message(FATAL_ERROR "A recompiled Xbox 360 title needs Clang (clang-cl on Windows).")
endif()
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(X360_CONTRACT 3)
set(CMAKE_MSVC_RUNTIME_LIBRARY MultiThreadedDLL)   # the runtime's, whatever this build's type: mods.h passes strings

set(X360_ROOT "${CMAKE_CURRENT_LIST_DIR}")
set(X360_RUNTIME "${X360_ROOT}")
if (NOT X360_CODEBREAKER)
    get_filename_component(X360_CODEBREAKER "${X360_ROOT}/../../../../.." ABSOLUTE)
endif()
if (NOT X360_BUILD_ROOT)
    set(X360_BUILD_ROOT "${X360_CODEBREAKER}/build/x360-runtime")
endif()
set(X360_PPC_SHARED "${X360_RUNTIME}/ppc_shared")
if (NOT X360_CODEBREAKER OR NOT EXISTS "${X360_CODEBREAKER}/thirdparty/Bundled/simde")
    message(FATAL_ERROR "X360_CODEBREAKER must name CodeBreaker's folder (it is \"${X360_CODEBREAKER}\").")
endif()
# SIMDe, the headers ppc_context.h (ppc_shared) is written on
set(X360_SIMDE "${X360_CODEBREAKER}/thirdparty/Bundled/simde")
# CPU level of the build: haswell (x86-64-v3) by default; x86-64-v2 for older CPUs.
set(X360_MARCH "haswell" CACHE STRING "-march of the build (haswell or x86-64-v2)")

# The runtime every title of this build uses: `x360_dll`, a target to depend on; X360_DLL_DIR has Xbox360.dll, Xbox360.lib and imports.txt.
function(x360_runtime_dll)
    if (TARGET x360_dll)
        return()
    endif()
    set(dir "${X360_ROOT}/prebuilt/${X360_MARCH}")
    if (EXISTS "${dir}/Xbox360.lib")
        add_custom_target(x360_dll)
    elseif (NOT EXISTS "${X360_ROOT}/runtime_lib/CMakeLists.txt")
        message(FATAL_ERROR "There is no ready-made Xbox 360 runtime for X360_MARCH=${X360_MARCH} in ${X360_ROOT}/prebuilt. Set xbox360_runtime to the runtime in CodeBreaker's source to build one.")
    else()
        string(SHA1 key "dll|${CMAKE_CXX_COMPILER}|${X360_MARCH}|${CMAKE_BUILD_TYPE}|${X360_CODEBREAKER}|${X360_ROOT}")
        string(SUBSTRING "${key}" 0 12 key)
        set(dir "${X360_BUILD_ROOT}/runtime-${key}")
        if (NOT EXISTS "${dir}/CMakeCache.txt")
            execute_process(COMMAND "${CMAKE_COMMAND}" -S "${X360_ROOT}/runtime_lib" -B "${dir}" -G Ninja
                    "-DCMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE}" "-DX360_MARCH=${X360_MARCH}" "-DX360_CODEBREAKER=${X360_CODEBREAKER}"
                    "-DCMAKE_CXX_COMPILER=${CMAKE_CXX_COMPILER}" "-DCMAKE_C_COMPILER=${CMAKE_C_COMPILER}"
                RESULT_VARIABLE configured)
            if (NOT configured EQUAL 0)
                message(FATAL_ERROR "The Xbox 360 runtime's build in ${dir} could not be configured")
            endif()
        endif()
        add_custom_target(x360_dll
            COMMAND "${CMAKE_COMMAND}" --build "${dir}" --target x360_runtime
            BYPRODUCTS "${dir}/Xbox360.lib" "${dir}/imports.txt"
            COMMENT "The Xbox 360 runtime (${dir})" USES_TERMINAL)
    endif()
    set_property(GLOBAL PROPERTY X360_DLL_DIR "${dir}")
endfunction()

# A title converted before the runtime was a DLL has a ppc_context.h of its own whose registers lie elsewhere: it gets this one.
function(x360_same_context dir)
    file(READ "${X360_PPC_SHARED}/ppc_context.h" context)
    set(context "#pragma once\n#include \"ppc_config.h\"\n\n${context}")
    set(have "")
    if (EXISTS "${dir}/ppc_context.h")
        file(READ "${dir}/ppc_context.h" have)
    endif()
    string(REPLACE "\r\n" "\n" context "${context}")
    string(REPLACE "\r\n" "\n" have "${have}")
    if (NOT have STREQUAL context)
        file(WRITE "${dir}/ppc_context.h" "${context}")
    endif()
endfunction()

function(x360_title target library_dir module_info)
    x360_runtime_dll()
    get_property(dll_dir GLOBAL PROPERTY X360_DLL_DIR)
    x360_same_context("${library_dir}")

    # the recompiled title: its generated code first, the shared indirect-call table force-included before it
    file(GLOB title_sources CONFIGURE_DEPENDS "${library_dir}/ppc_*.cpp")
    if (NOT title_sources)
        message(FATAL_ERROR "${library_dir} has no recompiled code (ppc_*.cpp): convert it with recompile-project first.")
    endif()
    add_library(${target}_title STATIC ${title_sources} "${module_info}")
    target_include_directories(${target}_title PRIVATE "${library_dir}" "${X360_PPC_SHARED}" "${X360_RUNTIME}/src"
        "${X360_SIMDE}")
    target_compile_options(${target}_title PRIVATE "/FI${X360_PPC_SHARED}/ppc_lookup.h" -fno-strict-aliasing
        -march=${X360_MARCH} /fp:strict -Wno-unused-label -Wno-unused-variable)

    # the title's other modules (recompile-project: src/modules/<key>/ppc, module_info.cpp): one library each, built with its own
    # ppc_config.h; their symbols carry the module's suffix, and the title's module_info lists them (modules.h: extras)
    get_filename_component(modules_root "${library_dir}/../modules" ABSOLUTE)
    set(module_libraries "")
    set(module_mappings "")
    file(GLOB module_dirs LIST_DIRECTORIES true CONFIGURE_DEPENDS "${modules_root}/*")
    foreach (module_dir IN LISTS module_dirs)
        if (NOT EXISTS "${module_dir}/ppc/ppc_func_mapping.cpp")
            continue()
        endif()
        get_filename_component(module_key "${module_dir}" NAME)
        x360_same_context("${module_dir}/ppc")
        file(GLOB module_sources CONFIGURE_DEPENDS "${module_dir}/ppc/ppc_*.cpp")
        add_library(${target}_mod_${module_key} STATIC ${module_sources} "${module_dir}/module_info.cpp")
        target_include_directories(${target}_mod_${module_key} PRIVATE "${module_dir}/ppc" "${X360_PPC_SHARED}" "${X360_RUNTIME}/src"
            "${X360_SIMDE}")
        target_compile_options(${target}_mod_${module_key} PRIVATE "/FI${X360_PPC_SHARED}/ppc_lookup.h" -fno-strict-aliasing
            -march=${X360_MARCH} /fp:strict -Wno-unused-label -Wno-unused-variable)
        list(APPEND module_libraries ${target}_mod_${module_key})
        list(APPEND module_mappings "${module_dir}/ppc/ppc_func_mapping.cpp")
    endforeach()

    # the project's own additions (mods/*.cpp beside src/, src/mods.h): objects, not a library, so that all of them are linked and a
    # title's function that one defines takes the place of the title's own
    get_filename_component(mods_dir "${library_dir}/../../mods" ABSOLUTE)
    file(GLOB mod_sources CONFIGURE_DEPENDS "${mods_dir}/*.cpp")
    set(mod_objects "")
    if (mod_sources)
        add_library(${target}_mods OBJECT ${mod_sources})
        target_include_directories(${target}_mods PRIVATE "${library_dir}" "${X360_PPC_SHARED}" "${X360_RUNTIME}/src"
            "${X360_SIMDE}")
        target_compile_options(${target}_mods PRIVATE "/FI${X360_PPC_SHARED}/ppc_lookup.h" -fno-strict-aliasing
            -march=${X360_MARCH} /fp:strict)
        target_compile_definitions(${target}_mods PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
        set(mod_objects $<TARGET_OBJECTS:${target}_mods>)
    endif()

    # stubs for the imports the runtime does not implement
    set(stubs "${CMAKE_CURRENT_BINARY_DIR}/${target}_imports_unimplemented.cpp")
    set(mapping_list "${CMAKE_CURRENT_BINARY_DIR}/${target}_mappings.txt")
    list(JOIN module_mappings "\n" mapping_lines)
    file(CONFIGURE OUTPUT "${mapping_list}" CONTENT "${library_dir}/ppc_func_mapping.cpp\n${mapping_lines}\n")
    add_custom_command(OUTPUT "${stubs}"
        COMMAND "${CMAKE_COMMAND}" "-DIMPLEMENTED=${dll_dir}/imports.txt" "-DOUT=${stubs}" "-DMAPPINGS=${mapping_list}"
            -P "${X360_ROOT}/tools/gen_import_stubs.cmake"
        DEPENDS "${X360_ROOT}/tools/gen_import_stubs.cmake" "${mapping_list}" "${library_dir}/ppc_func_mapping.cpp" ${module_mappings} x360_dll "${dll_dir}/imports.txt"
        COMMENT "Stubs for the kernel/XAM imports the runtime does not implement")
    set(start "${X360_RUNTIME}/src/title_start.cpp")
    add_executable(${target} "${stubs}" "${start}" ${mod_objects})
    add_dependencies(${target} x360_dll)
    target_include_directories(${target} PRIVATE "${X360_RUNTIME}/src" "${X360_PPC_SHARED}" "${X360_SIMDE}")
    target_link_libraries(${target} PRIVATE ${target}_title ${module_libraries} "${dll_dir}/Xbox360.lib")
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${dll_dir}/Xbox360.dll" "$<TARGET_FILE_DIR:${target}>")
    target_compile_options(${target} PRIVATE -fno-strict-aliasing -march=${X360_MARCH} /fp:strict /Z7)
    target_compile_definitions(${target} PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
    # The DirectX Shader Compiler (the Windows SDK's redistributable dxcompiler.dll and the dxil.dll that signs its output) beside
    # the program: the runtime compiles the translated shaders with it when it finds it (several times faster than FXC for the large
    # ones) and falls back to FXC when it does not. CB_DXC_DIR names another folder holding both.
    set(dxc_dir "")
    if (DEFINED ENV{CB_DXC_DIR} AND EXISTS "$ENV{CB_DXC_DIR}/dxcompiler.dll" AND EXISTS "$ENV{CB_DXC_DIR}/dxil.dll")
        set(dxc_dir "$ENV{CB_DXC_DIR}")
    else()
        set(sdk_roots "$ENV{ProgramFiles\(x86\)}/Windows Kits/10/bin" "$ENV{ProgramFiles}/Windows Kits/10/bin")
        if (DEFINED ENV{WindowsSdkDir})
            list(PREPEND sdk_roots "$ENV{WindowsSdkDir}/bin")
        endif()
        foreach (root IN LISTS sdk_roots)
            file(GLOB candidates LIST_DIRECTORIES false "${root}/*/x64/dxcompiler.dll")
            list(SORT candidates COMPARE NATURAL ORDER DESCENDING)
            foreach (candidate IN LISTS candidates)
                get_filename_component(candidate_dir "${candidate}" DIRECTORY)
                if (EXISTS "${candidate_dir}/dxil.dll")
                    set(dxc_dir "${candidate_dir}")
                    break()
                endif()
            endforeach()
            if (dxc_dir)
                break()
            endif()
        endforeach()
    endif()
    if (dxc_dir)
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${dxc_dir}/dxcompiler.dll" "${dxc_dir}/dxil.dll" "$<TARGET_FILE_DIR:${target}>"
            COMMENT "dxcompiler.dll and dxil.dll from ${dxc_dir}")
    else()
        message(WARNING "No dxcompiler.dll found (Windows SDK): shaders compile with FXC.")
    endif()
    # a Windows program: the log is <program>.log beside the title's files; a fatal error shows a box
    target_link_options(${target} PRIVATE /DEBUG /SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup)

    # The same title as a module of a dashboard's process (src/title_module.cpp X360RunTitle): one
    # console, the title under the dashboard's system. <target>.title.dll beside <target>.exe; the dashboard's game.ini names
    # it ("module").
    add_library(${target}_module SHARED "${stubs}" "${start}" ${mod_objects})
    set_target_properties(${target}_module PROPERTIES OUTPUT_NAME "${target}.title")
    add_dependencies(${target}_module x360_dll ${target})
    target_include_directories(${target}_module PRIVATE "${X360_RUNTIME}/src" "${X360_PPC_SHARED}" "${X360_SIMDE}")
    # its exports are the runtime's, passed on
    foreach (name RunTitle LibraryStart LibraryCall LibraryHostFunction LibraryStackArg LibraryImport LibraryTranslate LibraryAlloc LibraryFree)
        target_link_options(${target}_module PRIVATE "/EXPORT:X360${name}=Xbox360.X360${name}")
    endforeach()
    target_link_options(${target}_module PRIVATE /DEBUG /DELAYLOAD:Xbox360.dll)
    target_link_libraries(${target}_module PRIVATE ${target}_title ${module_libraries} "${dll_dir}/Xbox360.lib" delayimp)
    target_compile_options(${target}_module PRIVATE -fno-strict-aliasing -march=${X360_MARCH} /fp:strict /Z7)
    target_compile_definitions(${target}_module PRIVATE X360_TITLE_MODULE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
endfunction()
