# Writing a driver for Windows 9x

CodeBreaker's own assembler, C compiler and linker make a virtual device driver (`.VXD`) and its 16-bit half (`.DRV`) from source you write. Microsoft's driver kit is not
needed. A PCI sound driver made this way (a VxD in assembly and a DRV in C) plays in Windows 95 OSR2 in an emulated PC.

## The VxD

Assembly in MASM's syntax, no libraries. This one loads, does nothing and unloads:

```asm
; TINY.ASM
        .386p
_LTEXT  segment dword public use32 'LCODE'
_LTEXT  ends
_LDATA  segment dword public use32 'LCODE'
_LDATA  ends
_GROUP  group _LTEXT, _LDATA

_LDATA  segment
        public  TINY_DDB
TINY_DDB dd     0                       ; next, filled in by Windows
        dw      0400h                   ; made for Windows 4.0
        dw      0                       ; device number: none
        db      1, 0                    ; version 1.0
        dw      0
        db      'TINY    '
        dd      80000000h               ; no place of its own in the order
        dd      offset control
        dd      8 dup (0)
        dd      'Prev', 50h, 'Rsv1', 'Rsv2', 'Rsv3'
_LDATA  ends

_LTEXT  segment
control proc    near                    ; EAX = the message
        xor     eax, eax                ; yes to all of them: carry clear, and EAX = 0 for a program that opens it
        ret
control endp
_LTEXT  ends
        end
```

```powershell
codebreaker build --nasm --masm -f obj -o tiny.obj tiny.asm
codebreaker link option quiet format windows vxd dynamic name TINY.VXD file tiny.obj option nodefaultlibs,modname=TINY export TINY_DDB.1 segment CLASS LCODE PRELOAD NONDISCARDABLE
```

`dynamic` makes a driver that Windows loads on demand (Plug and Play, or `CreateFile("\\\\.\\TINY.VXD")`); without it, the driver is one that loads when Windows starts.

## The 16-bit half

A `.DRV` is a 16-bit DLL: C, and an entry point in assembly if it does not use the C library's. It needs OpenWatcom's headers and import libraries (`%WATCOM%` is its folder):

```powershell
codebreaker compile mydrv.c --target i86 -q -bt=windows -bd -ms -zu -3 -ox -s -zl -zls -i=%WATCOM%/h/win -i=%WATCOM%/h -fo=mydrv.obj
codebreaker build --nasm --masm -f obj -o entry.obj entry.asm
codebreaker link option quiet format windows dll initglobal option version=4.0 name MYDRV.DRV file entry.obj,mydrv.obj libpath %WATCOM%/lib286/win libpath %WATCOM%/lib286 library mmsystem,windows,clibs option modname=MYDRV
```

- `option version=4.0` marks the file as made for Windows 95. Without it MMSYSTEM takes a sound driver for one of Windows 3.x and does not use Plug and Play with it.
- `end LABEL` in the entry's assembly names where Windows enters the DLL.

## Limits

- CodeBreaker builds the driver; it does not write one for you, and it has no macros of Microsoft's kit (`VxDCall` and the service numbers are yours to declare).
- `codebreaker build --driver` is for another job: drivers CodeBreaker recovered, whose source includes the kit's files.
