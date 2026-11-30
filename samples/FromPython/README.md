# FromPython

The SDK's C interface from Python with nothing but `ctypes`: opaque handles, `cb_status` results, records of plain fields and `cb_string`
are all a C caller sees, so any language that calls C uses the SDK the same way. It opens a file and lists its exports (`binary.h`),
disassembles its entry point (`disasm.h`), runs a Z80 program to its HALT (`emulate.h`), and reads, walks and writes an L2 document
(`l2.h`). Not built: run it with Python 3.8 or later.

```
python samples\FromPython\main.py --sdk build\sdk lz32.dll
```
