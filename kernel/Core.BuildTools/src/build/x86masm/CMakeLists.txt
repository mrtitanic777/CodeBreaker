# cb_wasm: Open Watcom's assembler for files (OPEN_WATCOM.md), a library of Core.dll. The instruction table and the first part of the
# messages are those of the inline assembler (build/x86cc/asm). The host is build/tools/assembler.cpp.
file(GLOB CB_WASM_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_LIST_DIR}/*.cpp")
add_library(cb_wasm STATIC ${CB_WASM_SOURCES})
cb_apply_flags(cb_wasm)
target_compile_definitions(cb_wasm PRIVATE _CRT_SECURE_NO_WARNINGS _CRT_NONSTDC_NO_WARNINGS)
set_target_properties(cb_wasm PROPERTIES DISABLE_PRECOMPILE_HEADERS ON)   # (they would come before the two definitions)
if(NOT MSVC)
  target_compile_options(cb_wasm PRIVATE -Wno-switch)   # (the tokens are some 950, and a switch names those it wants)
endif()
