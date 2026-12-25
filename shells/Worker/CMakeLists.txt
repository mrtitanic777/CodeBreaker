# Worker.exe goes beside CodeBreaker.exe, which starts it.
cb_component()
set_target_properties(Worker.exe PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/Migrated/bin")
if(CB_PROGRAM_MANIFEST)
  target_sources(Worker.exe PRIVATE ${CB_PROGRAM_MANIFEST})   # (paths in UTF-8, as the other programs have them)
endif()
if(TARGET cb_tests)
  add_dependencies(cb_tests Worker.exe)
endif()
