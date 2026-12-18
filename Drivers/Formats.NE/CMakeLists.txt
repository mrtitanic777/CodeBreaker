# Formats.NE.dll: the New Executable driver: Windows 1.x to 3.x programs and DLLs, and 16-bit Windows 95 modules.
cb_component()
# The reading is CodeBreaker's NE reader (Formats.Windows), built into the DLL, with its own C runtime as cb_formats
# is built: nothing of the C++ library crosses the C interface (CbDriver.h).
target_link_libraries(Formats.NE.dll PRIVATE cb_formats)
set_target_properties(Formats.NE.dll PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
if(TARGET Formats.NE.dll.Tests)
  set_target_properties(Formats.NE.dll.Tests PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()
