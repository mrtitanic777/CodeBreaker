# Core.dll: the kernel. The object manager, its handles and the namespace every fact CodeBreaker knows lives in, and the
# decompiler engine.
cb_component()

# The engine's session, and its governor, which gives this DLL its operator new. The engine registers its printers and
# processors through static objects, so all of its library is linked in.
target_sources(Core.dll PRIVATE $<TARGET_OBJECTS:cb_decompiler_session> $<TARGET_OBJECTS:cb_decompiler_memory>)
if(MSVC)
  target_link_options(Core.dll PRIVATE "/WHOLEARCHIVE:$<TARGET_FILE:cb_decompiler>")
elseif(APPLE)
  target_link_options(Core.dll PRIVATE "LINKER:-force_load,$<TARGET_FILE:cb_decompiler>")
else()
  target_link_options(Core.dll PRIVATE "LINKER:--whole-archive,$<TARGET_FILE:cb_decompiler>,--no-whole-archive")
endif()
if(CB_ENGINE_PROFILE STREQUAL "learn")
  target_link_options(Core.dll PRIVATE -fprofile-generate)   # (what writes the record)
endif()
# The programs' libraries load it when they run (base/kernel.hpp): it is there when they are built.
if(TARGET cb_base)
  add_dependencies(cb_base Core.dll)
endif()
