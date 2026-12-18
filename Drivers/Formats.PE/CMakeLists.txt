# Formats.PE.dll: the Portable Executable driver: 32- and 64-bit Windows programs and DLLs.
cb_component()
# The reading is CodeBreaker's PE reader (Formats.Windows), built into the DLL.
target_link_libraries(Formats.PE.dll PRIVATE cb_formats)
# (its own C runtime, as cb_formats is built: nothing of the C++ library crosses the C interface, CbDriver.h)
set_target_properties(Formats.PE.dll PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
if(TARGET Formats.PE.dll.Tests)
  set_target_properties(Formats.PE.dll.Tests PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()
