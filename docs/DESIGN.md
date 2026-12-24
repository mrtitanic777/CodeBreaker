# CodeBreaker as a system: the design

CodeBreaker turns binaries back into readable source. CodeBreakerV2 rebuilds it the way Windows NT is built: a platform
layer that hides the operating system, a kernel that owns every object, drivers that understand binary formats,
subsystems that decompile and write languages, an SDK library, and shells on top. The rules that keep it that
way are in [`RULES.md`](../RULES.md); how the first repository's code came here is in
[`MIGRATION.md`](MIGRATION.md).

## The layers

```
  Shells        CodeBreaker.exe    the one program: commands, window, MCP server
     |
  SDK           CodeBreaker.lib + CodeBreaker.h            what every program links
     |
  Drivers       Formats.Windows.dll  Formats.Xbox.dll ...  Subsystems   Decompiler, Language.L2, Emulator ...
     |                                                         |
  Kernel        Core.dll        object manager, handles, namespace, driver and subsystem loading
     |
  Platform      Platform.dll    files, modules, time, the operating system (Windows; POSIX stubbed)
```

A layer calls only the layers below it (rule 3). Drivers and subsystems never call each other: they meet in
Core's namespace, where a driver publishes what it read and a subsystem reads it. Every arrow is a C ABI: exported
functions with fixed ordinals, opaque handles and caller-owned buffers (rule 4). Inside a binary the code is
typed C++20.

## Platform.dll: the HAL

The only code that includes `windows.h` or `unistd.h`. It exports files (open, size, read at an offset, close),
modules (load, find a symbol, unload: how Core loads drivers), time (system time in 100 ns units since 1601,
monotonic time) and debug output. It owns the status-code registry, `CbStatus.h`: NT-style 32-bit codes where a
negative value is an error, so every layer above speaks one error language.

## Core.dll: the kernel and its object manager

Core owns one tree of named objects, the namespace. Every object has a type, a name, a parent, children, a
handle count and a reference count. A caller never holds a pointer to an object, only a handle:

| Call | Does |
|---|---|
| `CbCore_CreateObject(path, type, flags, &h)` | makes an object at a path (the parent must exist) and opens it |
| `CbCore_OpenObject(path, &h)` | finds an object by path and opens a handle |
| `CbCore_QueryObject(h, &info)` / `CbCore_QueryObjectByPath` | type, name, counts, children, creation time |
| `CbCore_EnumerateDirectory(h, i, ...)` | the i-th child's name, in name order |
| `CbCore_CloseHandle(h)` | closes; an object with no handles, no children and no `PERMANENT` flag is deleted |

A handle is a table index plus a generation, so a stale handle fails with `CB_STATUS_INVALID_HANDLE` instead
of reaching a reused slot. References: each handle, each child and the `PERMANENT` flag hold one; at zero the
object leaves its parent, which may then go too.

The namespace at start:

```
\Drivers          loaded drivers, one object each
\Modules          binaries being worked on: \Modules\<name>\Sections\..., \Functions\<VA>\Body
\ObjectTypes      one object per registered type, with its owner component
\Subsystems       loaded subsystems
```

Object types are registered once, by their owner (rule 8); `CbObjectTypes.h` lists every type and its owner.

## The driver model

A format driver (`Formats.Windows.dll`, `Formats.Consoles.dll`, ...) is a DLL with one export, its entry point, named for
its component: `Formats.Windows.dll` exports `CbFormatsWindows_DriverEntry`. `CbSdk_Start` loads every `Formats.*.dll`
beside the program through Platform (`CbCore_LoadDriver`), and Core calls the entry point, which fills a dispatch
table of requests (`CbDriver.h`), as an NT driver fills its major-function table:

| Request | Answers |
|---|---|
| `Probe` | how sure the driver is, 0 to 100, that these bytes are its format |
| `OpenImage` | parse the bytes into the driver's own image |
| `QueryImage` | format, machine, address width, image base, entry point, module name |
| `ListSections` | the image's sections or segments, one at a time |
| `ReadBytes` | bytes at an address, as far as the file has them |
| `ListFunctions` | the entry point and the exports (later: the functions found) |
| `CloseImage` | release the image |

`CbCore_OpenImage(path)` reads the file through Platform, asks every driver to `Probe`, opens it in the surest, and
makes `\Modules\<file name>`, a Module object whose body holds the bytes and the driver's image. Every later
request on that handle (`CbCore_QueryImage`, `EnumerateSections`, `ReadImage`, `EnumerateFunctions`) goes to that
driver; closing the module's last handle closes the image in the driver. The table is a versioned C struct (Core
sets its size, the driver its version), so Core refuses a driver built for a newer table. A loaded driver appears
as `\Drivers\<its DLL>`.

An address is what the image's code uses: a virtual address for a flat image (PE), segment and offset for a
segmented one (NE: the segment number in the high 16 bits).

```
CodeBreaker open lz32.dll
  -> CbCore_OpenImage          reads the file (Platform)
  -> Probe in every driver     Formats.Windows.dll: 100, the others: 0
  -> OpenImage in the driver   \Modules\lz32.dll
  -> QueryImage, ListSections, ListFunctions   printed by the shell
  -> CloseHandle               CloseImage in the driver
```

## Subsystems over L2

A subsystem is a DLL that registers with Core like a driver but works on objects rather than files. Decompiler
subsystems (`Decompiler.x86.dll`, `Decompiler.68000.dll`, ...) read a function's bytes through the module's driver
and produce L2, CodeBreaker's typed intermediate language, as the function's `Body` object. Language subsystems
(`Language.C.dll`, `Language.Cpp.dll`, `Language.Java.dll`, ...) read L2 and write source in their language. So
any decompiler pairs with any language, and adding one of either adds a row or a column, not a matrix. L2 itself
is a Core-registered object type; its definition is a public header, owned by the component that owns L2 (a
subsystem of its own, `Language.L2.dll`, when it moves).

## The SDK and the shells

`CodeBreaker.lib` with `CodeBreaker.h` is what every program links: start and stop the system, walk the namespace,
open a module, decompile a function, name a status. It is a static library over Core's exports, like
`kernel32.lib` over `ntdll`.

There is one program, `CodeBreaker.exe` (`Shells/CodeBreaker`): one command table with the app's commands, window and
servers (the library `Shells/CodeBreaker.App`) and the shell's own over the kernel (`open`, `list`, `namespace` ...). The
kernel and the drivers are loaded by the first command that asks for them. A shell never includes a Core header directly.

The window, the commands, the MCP server and `cbsdk.dll` open a person's file through `Sdk/CodeBreaker.Files`. A disc, disk
image, cabinet or archive is always opened by Core and read by its driver. A program is described by the driver that claims it:
when that is one of CodeBreaker's own, by the reader the driver is made of, which knows more than the driver interface carries
(and with no other driver loaded, Core need not be asked). So a format is added by putting a `Formats.<Name>.dll` beside the
program: `info`, `open`, the window, the MCP server and the SDK all read it then.

## Building and checking

CMake, one target per component named for its binary, each buildable alone; output in `build/`.
`Build.cmd` builds with MSVC, clang and GCC in `Release` and `Checked`. Every build first runs
`RuleCheck`, which enforces the rules and regenerates [`INDEX.md`](../INDEX.md), the map of
every component, export and dependency.

`Build.cmd gcc32 Release` builds the same source as a 32-bit program for Windows XP and later. `CodeBreaker.Start` finds out what
computer it is on and runs the 64-bit or the 32-bit program ([USB stick](guides/usb.md)). A Windows function newer than XP is
loaded when it is first called (`Migration/DelayImports.cmake`) or looked up with `win::find_function`, never imported outright.
