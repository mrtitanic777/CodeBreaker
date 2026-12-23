# describe_dll.ps1 -Dll FILE -Out FILE [-Limit N] -- a description decompiler.exe reads (docs/design/decompiler-fork.md) of a
# DLL's first N functions, found as the targets of its calls that follow padding: a load for speed work, not what `decompile` makes.
param([Parameter(Mandatory)][string]$Dll, [Parameter(Mandatory)][string]$Out, [int]$Limit = 200)
$ErrorActionPreference = 'Stop'
$b = [IO.File]::ReadAllBytes($Dll)
$pe = [BitConverter]::ToInt32($b, 60)
$wide = [BitConverter]::ToUInt16($b, $pe + 4) -eq 0x8664
$optional = $pe + 24
$base = if ($wide) { [BitConverter]::ToInt64($b, $optional + 24) } else { [long][BitConverter]::ToUInt32($b, $optional + 28) }
$sections = $optional + [BitConverter]::ToUInt16($b, $pe + 20)
$lines = [Collections.Generic.List[string]]::new()
$lines.Add("arch`t" + $(if ($wide) { 'x86:LE:64:default:windows' } else { 'x86:LE:32:default:windows' }))
$found = [Collections.Generic.SortedSet[long]]::new()
for ($i = 0; $i -lt [BitConverter]::ToUInt16($b, $pe + 6); ++$i) {
    $at = $sections + $i * 40
    $va = [BitConverter]::ToInt32($b, $at + 12); $size = [BitConverter]::ToInt32($b, $at + 16); $raw = [BitConverter]::ToInt32($b, $at + 20)
    $lines.Add(("bytes`t{0:x}`t{1}`t{2:x}`t{3:x}" -f ($base + $va), $Dll, $raw, $size))
    if (-not ($b[$at + 36] -band 0x20)) { continue }
    $end = $raw + $size - 8
    for ($k = [Array]::IndexOf($b, [byte]0xE8, $raw, $size); $k -ge 0 -and $k -lt $end; $k = [Array]::IndexOf($b, [byte]0xE8, $k + 1, $raw + $size - $k - 1)) {
        $to = [long]$k + 5 + [BitConverter]::ToInt32($b, $k + 1)
        if ($to -gt $raw -and $to -lt $end -and $b[$to - 1] -in 0xCC, 0x90 -and $b[$to] -ne 0xCC) { [void]$found.Add($base + $va + $to - $raw) }
    }
}
foreach ($a in ($found | Select-Object -First $Limit)) { $lines.Add(("F`t{0:x}`tsub_{0:x}`t-1" -f $a)) }
[IO.File]::WriteAllText($Out, ($lines -join "`n") + "`n")
if ($found.Count -eq 0) { throw "no functions found in $Dll" }
