# Discovery.exe: the 32-bit build uses no C runtime and only a 386's instructions, so that it starts where CodeBreaker does not.
if(NOT WIN32)
  return()   # (it looks at a Windows computer)
endif()
cb_component()
if(MINGW AND CMAKE_SIZEOF_VOID_P EQUAL 4)
  set(old_computer -march=i386 -mno-sse2 -mno-sse -mfpmath=387 -ffreestanding -fno-asynchronous-unwind-tables -fno-stack-protector
                   -fno-tree-loop-distribute-patterns)   # (else a loop becomes a call of memset, which is not there)
  target_compile_options(Discovery.exe.Objects PRIVATE ${old_computer})
  target_compile_options(Discovery.exe PRIVATE ${old_computer})
  target_compile_definitions(Discovery.exe PRIVATE CB_NO_RUNTIME)
  # Its own link options, not the programs' (CbBuildSettings.cmake), which bring the C++ runtime in.
  set_target_properties(Discovery.exe PROPERTIES LINK_OPTIONS
    "-nostdlib;-s;-Wl,-e,_DiscoveryStart;-Wl,--major-os-version=3,--minor-os-version=10,--major-subsystem-version=3,--minor-subsystem-version=10;-Wl,--disable-dynamicbase"
    LINK_LIBRARIES "Discovery.exe.Objects;kernel32")
endif()
