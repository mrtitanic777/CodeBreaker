# xp_imports.ps1 PROGRAM -- a 32-bit program asks Windows, before it starts, only for functions Windows XP has: those of xp_imports.txt. One more and XP
# does not start it at all. A newer function is looked up when it is called instead (cb_delay_import in cmake/DelayImports.cmake); one that XP
# does have is added to the list, after a look at XP's own DLL.
param([Parameter(Mandatory)][string]$Program)
$objdump = Join-Path $(if ($env:CB_MINGW32) { $env:CB_MINGW32 } else { 'C:\msys64\mingw32' }) 'bin\objdump.exe'
$dll = ''
$asked = & $objdump -p $Program | ForEach-Object {
    if ($_ -match '^\tDLL Name: (\S+)') { $dll = $Matches[1].ToLower() }
    elseif ($_ -match '^\t[0-9a-f]+\s+(<none>|\d+)\s+[0-9a-f]+\s+(\S+)') { "$dll $($Matches[2])" }
}
if (-not $asked) { Write-Output "no imports were read from $Program"; exit 1 }
$known = [Collections.Generic.HashSet[string]]@(Get-Content (Join-Path $PSScriptRoot 'xp_imports.txt'))
$new = @($asked | Sort-Object -Unique | Where-Object { -not $known.Contains($_) })
if ($new.Count) { Write-Output "Windows XP may not have:"; $new; exit 1 }
