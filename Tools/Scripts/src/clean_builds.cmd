@echo off
rem clean_builds.cmd -- delete build output that can be rebuilt, and report the space freed. It never touches source,
rem git history, or build\msvc (the build everyone works in: codebreaker.exe and the tests run from it).
rem
rem   - every worktree under .claude\worktrees: its build folder
rem   - the other compilers' builds (build\clang, build\gcc, build\linux), build\asan, and the packaging's folders
rem   - copies of a running program moved aside by a build (*.old-*.exe under build\msvc)
rem     clean_builds.cmd --dry-run   only says what it would delete
rem A folder that is a link, or holds one, is left alone and named.
rem It never walks work\: work holds links (junctions) to toolchains, test-inputs and other repositories, and a recursive
rem delete there once followed them and removed every program and library in those folders (2026-12-03). Each job deletes
rem its own folder under work when it is done.
setlocal
set ROOT=%~dp0..\..\..
set DRY=0
if /i "%~1"=="--dry-run" set DRY=1
powershell -NoProfile -ExecutionPolicy Bypass -Command ^
  "$root = (Resolve-Path '%ROOT%').Path; $before = ([IO.DriveInfo]::new($root.Substring(0,2))).AvailableFreeSpace;" ^
  "$dirs = @();" ^
  "$wt = Join-Path $root '.claude\worktrees'; if (Test-Path $wt) { foreach ($d in Get-ChildItem $wt -Directory) {" ^
  "  $c = Join-Path $d.FullName 'build'; if (Test-Path $c) { $dirs += $c } } };" ^
  "foreach ($n in 'clang','gcc','linux','asan','package-check','release') { $c = Join-Path $root ('build\' + $n); if (Test-Path $c) { $dirs += $c } };" ^
  "$link = [IO.FileAttributes]::ReparsePoint;" ^
  "foreach ($p in $dirs) { if ((Get-Item $p -Force).Attributes -band $link) { Write-Host ('skipped, a link: ' + $p); continue };" ^
  "  $inside = Get-ChildItem $p -Recurse -Force -Attributes ReparsePoint -ErrorAction SilentlyContinue | Select-Object -First 1;" ^
  "  if ($inside) { Write-Host ('skipped, it holds a link: ' + $inside.FullName); continue };" ^
  "  if ('%DRY%' -eq '1') { Write-Host ('would delete ' + $p); continue };" ^
  "  Write-Host ('deleting ' + $p); cmd /c rmdir /s /q ('\"' + $p + '\"') 2>$null };" ^
  "$old = @(Get-ChildItem (Join-Path $root 'build\msvc\Migrated\bin'),(Join-Path $root 'build\msvc\bin') -Recurse -File -Filter '*.old-*.exe' -ErrorAction SilentlyContinue);" ^
  "foreach ($f in $old) { if ('%DRY%' -eq '1') { Write-Host ('would delete ' + $f.FullName) } else { Remove-Item $f.FullName -Force -ErrorAction SilentlyContinue } };" ^
  "$after = ([IO.DriveInfo]::new($root.Substring(0,2))).AvailableFreeSpace;" ^
  "'clean_builds: freed {0:N1} GB; {1:N1} GB free' -f (($after-$before)/1GB), ($after/1GB)"
