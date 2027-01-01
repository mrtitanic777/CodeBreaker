# flame_link.ps1 CHECKOUT OUT -- response files that link the programs and libraries of the last Release build again, from the same objects, with a .map of
# their functions' names, and with allocators that note who holds the memory (heap_note.hpp). Prints one name per line; nothing in build\msvc is changed.
param([string]$checkout, [string]$out)
$ErrorActionPreference = 'Stop'
$build = "$checkout\build\msvc"
$speed = "$checkout\tools\Scripts\src\speed"
# the two allocators, each with its new and delete telling heap_note
$note = "#include `"$speed\heap_note.hpp`"`r`n"
$a = [IO.File]::ReadAllText("$checkout\shells\CodeBreaker.App\src\app\Windows\allocator_main.cpp")
$a = [regex]::Replace($a, '(?m)^(void\* operator new.*\{ return )(alloc\w*\(n\));', '$1heap_note::made($2, n);')
$a = [regex]::Replace($a, '(?m)^(void operator delete.*\{ )release\(p\);', '$1heap_note::gone(p); release(p);')
[IO.File]::WriteAllText("$out\allocator_note.cpp", $note + $a)
$g = [IO.File]::ReadAllText("$checkout\kernel\Core.Decompiler\src\decompile\engine\governor_memory.cc") -replace "`r`n", "`n"
$g = $g.Replace("void* operator new(std::size_t n) {`n", "static void* plain_new(std::size_t n) {`n").Replace("void operator delete(void* p) noexcept {`n", "static void plain_delete(void* p) noexcept {`n")
$g = $g.Replace("void operator delete(void* p, std::size_t) noexcept { operator delete(p); }", "void* operator new(std::size_t n) { return heap_note::made(plain_new(n), n); }`nvoid operator delete(void* p) noexcept { heap_note::gone(p); plain_delete(p); }`nvoid operator delete(void* p, std::size_t) noexcept { operator delete(p); }")
if (-not $g.Contains('heap_note::made') -or -not $a.Contains('heap_note::made')) { throw 'the allocators have changed: see flame_link.ps1' }
[IO.File]::WriteAllText("$out\governor_memory_note.cc", $note + $g)
# the judge has the C library's own; its heap is told of the same way
$plain = "#include <cstdlib>`r`n#include <new>`r`nvoid* operator new(std::size_t n) { if (void* p = std::malloc(n ? n : 1)) return heap_note::made(p, n); throw std::bad_alloc(); }`r`n"
$plain += "void operator delete(void* p) noexcept { if (p) heap_note::gone(p); std::free(p); }`r`nvoid operator delete(void* p, std::size_t) noexcept { operator delete(p); }`r`n"
$plain += "void* operator new[](std::size_t n) { return operator new(n); }`r`nvoid operator delete[](void* p) noexcept { operator delete(p); }`r`nvoid operator delete[](void* p, std::size_t) noexcept { operator delete(p); }`r`n"
[IO.File]::WriteAllText("$out\judge_note.cpp", $note + $plain)
$wanted = @{}
foreach ($n in 'CodeBreaker.exe','Judge.exe','Worker.exe','decompiler.exe','pcodecheck.exe','Core.dll','CodeBreaker.dll','Platform.dll','DotNet.dll','Formats.Archives.dll','Formats.Consoles.dll','Formats.Media.dll','Formats.Windows.dll','Formats.Xbox.dll') { $wanted[$n] = $true }
$name = $null
foreach ($line in [IO.File]::ReadLines("$build\CMakeFiles\impl-Release.ninja")) {
    if ($line -match '^build (?:Migrated\\)?bin\\Release\\([\w.]+)(?: \S+)?: CXX_(EXECUTABLE|SHARED_LIBRARY)_LINKER\S* (.*)$' -and $wanted[$Matches[1]]) {
        $name = $Matches[1]
        $files = @(($Matches[3] -split ' \|')[0].Trim() -split '\s+')
        $flags = ''
        $manifests = ''
    } elseif ($name -and $line -match '^  LINK_FLAGS = (.*)') { $flags = $Matches[1] }
    elseif ($name -and $line -match '^  LINK_LIBRARIES = (.*)') { $files += $Matches[1].Trim() -split '\s+' }
    elseif ($name -and $line -match '^  MANIFESTS = (.*)') { $manifests = $Matches[1] }
    elseif ($name -and $line -eq '') {
        $files = $files | ForEach-Object { if ($_ -match 'allocator_main\.cpp\.obj$') { "$out\allocator_note.obj" } elseif ($_ -match 'governor_memory\.cc\.obj$') { "$out\governor_memory_note.obj" } else { $_ } }
        if ($name -eq 'Judge.exe') { $files = @("$out\judge_note.obj") + $files }
        $flags = $flags -replace '/NOIMPLIB|/NOEXP', ''
        $lines = @($flags) + $files + @("/OUT:`"$out\$name`"", "/MAP:`"$out\$([IO.Path]::GetFileNameWithoutExtension($name)).$([IO.Path]::GetExtension($name).Substring(1)).map`"", "/IMPLIB:`"$out\$name.lib`"", '/OPT:REF', '/OPT:NOICF')
        if ($name.EndsWith('.dll')) { $lines += '/DLL' }
        foreach ($m in ($manifests -split '\s+' | Where-Object { $_ })) { $lines += "/MANIFEST:EMBED"; $lines += "/MANIFESTINPUT:`"$m`"" }
        [IO.File]::WriteAllLines("$out\$name.rsp", $lines)
        $name
        $name = $null
    }
}
