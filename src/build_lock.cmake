# One build at a time in a build folder.
#
# Ninja does not lock its folder: two builds started in one (two sessions' `cmake --build build`) write .ninja_log and .ninja_deps at
# once, leave it cut short ("ninja: warning: premature end of file; recovering"), and the next build rebuilds
# everything. So CMAKE_MAKE_PROGRAM is a wrapper written here, in the build folder: it takes a Windows mutex named for
# the folder, then runs the real ninja. A second build waits for the first ("waiting for another build in ..."). A build
# that dies gives the mutex back with its process, so no lock is ever left behind.
#
# CMake's own trial builds run ninja in other folders (CMakeFiles/CMakeScratch/...): those take no lock, so a configure
# that a locked build starts cannot wait on itself. Under the lock, before each build, the wrapper has ninja rewrite its logs
# (`ninja -t recompact`, half a second): a deps log with one bad record in it -- two builds at once, or one stopped mid-write --
# is "recovered" on every load but never cut short, every record after the bad one is lost, and every build rebuilds everything.
# `ninja -C build` called directly passes by the lock: use `cmake --build build`.
if(NOT (WIN32 AND CMAKE_GENERATOR MATCHES "Ninja"))
  return()
endif()
set(cb_lock_cmd "${CMAKE_BINARY_DIR}/ninja_locked.cmd")
if(NOT CB_REAL_NINJA OR CB_REAL_NINJA STREQUAL cb_lock_cmd)
  set(CB_REAL_NINJA "${CMAKE_MAKE_PROGRAM}" CACHE FILEPATH "the ninja the build folder's lock runs (build_lock.cmake)" FORCE)
endif()
string(MD5 cb_lock_key "${CMAKE_BINARY_DIR}")
file(TO_NATIVE_PATH "${CB_REAL_NINJA}" cb_real_native)
file(TO_NATIVE_PATH "${CMAKE_BINARY_DIR}" cb_dir_native)
file(CONFIGURE OUTPUT "${CMAKE_BINARY_DIR}/ninja_locked.ps1" NEWLINE_STYLE CRLF @ONLY CONTENT [[
# written by src/build_lock.cmake: one build at a time in @cb_dir_native@
$real = '@cb_real_native@'
$here = (Get-Location).ProviderPath.TrimEnd('\')
if ($here -ne '@cb_dir_native@'.TrimEnd('\') -or $args -contains '-t') { & $real @args; exit $LASTEXITCODE }   # (CMake's trial builds, elsewhere, and ninja's tools -- `-t wincodepage`, asked by a configure inside a locked build -- take no lock)
$m = [System.Threading.Mutex]::new($false, 'Local\codebreaker-build-@cb_lock_key@')
$held = $false
try {
  try { $held = $m.WaitOne(0) } catch [System.Threading.AbandonedMutexException] { $held = $true }
  if (-not $held) {
    [Console]::Error.WriteLine('waiting for another build in @cb_dir_native@ to finish (one build at a time: src/build_lock.cmake)')
    try { $held = $m.WaitOne() } catch [System.Threading.AbandonedMutexException] { $held = $true }
  }
  # (ninja's own rewrite of its logs first, half a second: a deps log one bad record spoils -- two builds at once, one stopped
  # mid-write -- is "recovered" on every load but never cut, and every record after it is lost: each build then rebuilds everything)
  & $real -t recompact *> $null
  & $real @args
  $code = $LASTEXITCODE
} finally {
  if ($held) { $m.ReleaseMutex() }
  $m.Dispose()
}
exit $code
]])
file(CONFIGURE OUTPUT "${cb_lock_cmd}" NEWLINE_STYLE CRLF @ONLY CONTENT [[
@echo off
rem written by src/build_lock.cmake: the real ninja, one build at a time in this folder
if /i "%~1"=="--version" ("@cb_real_native@" --version & exit /b)
powershell -NoLogo -NoProfile -ExecutionPolicy Bypass -File "%~dp0ninja_locked.ps1" %*
exit /b %ERRORLEVEL%
]])
set(CMAKE_MAKE_PROGRAM "${cb_lock_cmd}" CACHE FILEPATH "ninja behind the build folder's lock (build_lock.cmake)" FORCE)
