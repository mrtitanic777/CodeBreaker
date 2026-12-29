# Open Watcom's Windows headers, declarations only

What CodeBreaker reads of Windows' functions, constants and structures on a computer where Open Watcom is not installed
(`HeaderFolders::standard`, kernel/Core.Knowledge). `nt` is Open Watcom's `h/nt` (Win32), `win` its `h/win` (Windows 3).

Each file is the header of the same name with only its function declarations, numeric constants, structure definitions and packing
changes left, one to a line. They are for reading by CodeBreaker, not for compiling with.

They come from the Open Watcom fork CodeBreaker is built with (https://github.com/mrtitanic777/open-watcom-v2, branch `codebreaker`),
copyright the Open Watcom Contributors and Sybase, under the Sybase Open Watcom Public License 1.0: `LICENSE.txt`. No file here comes
from Microsoft.

Do not edit them. `cb_tests --filter source.shipped_headers` compares everything read of them with what is read of the installed Open
Watcom; with `CB_REGOLD=1` it writes them again.
