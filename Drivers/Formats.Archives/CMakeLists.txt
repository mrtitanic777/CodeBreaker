# Formats.Archives: split from Drivers/Formats (Migration/SplitArea.py). Its readers are built into cb_formats by
# Migration/Build.cmake (the C++ readers the rest of CodeBreaker calls, until those calls go through Core); its driver,
# Formats.Archives.dll, is src/driver/ over those readers (cb_component: a migrated family that is a driver).
cb_component()
