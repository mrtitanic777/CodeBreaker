# Discovery.exe

## Purpose

Discovery Mode's probe, for a computer nobody has tried CodeBreaker on. It says what Windows, processor and memory the computer has, reads
from CodeBreaker's own files which functions they need, looks for each in this Windows' DLLs, and says how CodeBreaker can run there:

| Mode | Exit code |
|---|---|
| everything on this computer | 0 |
| small jobs only (too little memory for more) | 1 |
| a kernel on another computer (it does not start here) | 2 |

The report, `Discovery01.txt` beside it, also lists every DLL with its version and the functions of the main ones, by name: what is needed
to write the missing part. Exit code 10: the report could not be written.

It reads only Windows' system folder and its own, runs nothing it finds, copies no file, and names neither the computer nor its user.
The 32-bit build needs a 386 and `kernel32.dll`; it uses only functions Windows NT 3.1 and Windows 95 have. `ProgramFile.c` reads a file's
import, export and version tables, `RunMode.c` holds the rule for the mode, `Windows/WindowsDiscovery.c` everything that asks Windows.

Not done yet: a 16-bit build for Windows 3.1, reading a computer that does not start, and running CodeBreaker in the mode it finds.

## Exports

None: a program.

## Dependencies

None: it must run where nothing else of CodeBreaker does.
