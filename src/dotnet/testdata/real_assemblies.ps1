# real_assemblies.ps1 -- records what ilspycmd 11.0 writes for each assembly in inputs\real (golden\real_assemblies.txt): the file's name,
# the SHA-256 of the C# ilspycmd writes with -o (UTF-8), and its line count. The test dotnet.decompiler.csharp.real_assemblies_match_ilspycmd
# compares the port's output with these. Needs the installed ilspycmd 11.0 (dotnet tool install -g ilspycmd --version 11.0.0.9375).
#
#     powershell -NoProfile -File src\dotnet\testdata\real_assemblies.ps1
$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot
$work = Join-Path $here '..\..\..\work\ilspy-port\real-assemblies'
$version = (& ilspycmd --version | Select-Object -First 1)
if ($version -notmatch '^ilspycmd: 11\.0\.') { throw "needs ilspycmd 11.0 (found: $version)" }
$lines = @("# what ilspycmd 11.0 writes for each assembly in inputs\real (real_assemblies.ps1): file, SHA-256 of the C#, lines")
foreach ($dll in Get-ChildItem (Join-Path $here 'inputs\real\*.dll') | Sort-Object Name) {
    if (Test-Path $work) { Remove-Item -LiteralPath $work -Recurse -Force }
    New-Item -ItemType Directory -Path $work | Out-Null
    & ilspycmd --disable-updatecheck -o $work $dll.FullName | Out-Null
    if ($LASTEXITCODE -ne 0) { throw "ilspycmd failed on $($dll.Name)" }
    $cs = Get-ChildItem (Join-Path $work '*.cs') | Select-Object -First 1
    $hash = (Get-FileHash -Algorithm SHA256 $cs.FullName).Hash.ToLowerInvariant()
    $count = @(Get-Content -LiteralPath $cs.FullName).Count   # (every line, the empty ones too)
    $lines += "$($dll.Name) $hash $count"
}
Remove-Item -LiteralPath $work -Recurse -Force
Set-Content -LiteralPath (Join-Path $here 'golden\real_assemblies.txt') -Value $lines -Encoding ascii
