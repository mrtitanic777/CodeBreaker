# testprof_link.ps1 BUILD_FOLDER PROGRAM OUT.rsp -- the objects and libraries the build links PROGRAM's Release version from, one per line.
param([string]$build, [string]$program, [string]$out)
$start = "build Migrated\bin\Release\$program.exe"   # (": rule files", or first " | IMPORT.LIB")
$found = $false
$files = @()
foreach ($line in [IO.File]::ReadLines("$build\CMakeFiles\impl-Release.ninja")) {
    if ($line.StartsWith($start)) {
        $found = $true
        $files += ($line.Substring($line.IndexOf(": ") + 1) -split ' \|')[0].Trim() -split '\s+' | Select-Object -Skip 1
    } elseif ($found -and $line -match '^  LINK_LIBRARIES = (.*)') {
        $files += $Matches[1].Trim() -split '\s+'
    } elseif ($found -and $line -eq '') { break }
}
if (-not $found) { Write-Error "$program is not a program of $build"; exit 1 }
[IO.File]::WriteAllLines($out, $files)
