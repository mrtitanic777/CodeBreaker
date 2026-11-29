"""FromPython -- the CodeBreaker SDK's C interface from Python, with nothing but ctypes: the ABI is plain C (opaque handles, cb_status
results, records of plain fields, cb_string), so any language that can call a C function uses it the same way.

    python FromPython/main.py --sdk <the SDK's install prefix> lz32.dll       open a file, list its exports, disassemble its entry point,
                                                                             run a Z80 program and walk a document of L2
    python FromPython/main.py --sdk <prefix> --state <folder> lz32.dll       a state folder of its own (cb_init_options.state_dir)

Run it with the SDK's bin/ (cbsdk.dll and the engines beside it) where --sdk says, or on PATH.
"""
import argparse
import ctypes as C
import os
import sys

# ---- the declarations (cb.h, binary.h, disasm.h, emulate.h, l2.h) ------------------------------------------------------------------

CB_OK = 0


class cb_init_options(C.Structure):
    _fields_ = [("struct_size", C.c_uint32), ("data_root", C.c_char_p), ("state_dir", C.c_char_p)]


class cb_string(C.Structure):
    _fields_ = [("data", C.c_char_p), ("size", C.c_size_t)]


class cb_address(C.Structure):
    _fields_ = [("offset", C.c_uint64), ("segment", C.c_uint32), ("style", C.c_uint32)]


class cb_export(C.Structure):
    _fields_ = [("name", C.c_char_p), ("ordinal", C.c_uint64), ("address", cb_address), ("forward", C.c_char_p)]


class cb_section(C.Structure):
    _fields_ = [("name", C.c_char_p), ("address", cb_address), ("size", C.c_uint64), ("file_offset", C.c_uint64), ("file_size", C.c_uint64),
                ("code", C.c_uint32)]


class cb_instruction(C.Structure):
    _fields_ = [("address", C.c_uint64), ("length", C.c_uint32), ("flow", C.c_uint32), ("mnemonic", C.c_char_p), ("operands", C.c_char_p),
                ("target", C.c_uint64), ("has_target", C.c_uint32)]


class cb_cpu_run_result(C.Structure):
    _fields_ = [("steps", C.c_uint64), ("stop", C.c_uint32)]


def declare(lib):
    """The prototypes ctypes is to call by (restype and argtypes), from the headers."""
    p = C.c_void_p
    table = {
        "cb_version_string": (C.c_char_p, []),
        "cb_last_error": (C.c_char_p, []),
        "cb_status_name": (C.c_char_p, [C.c_int]),
        "cb_init": (C.c_int, [C.POINTER(cb_init_options)]),
        "cb_shutdown": (None, []),
        "cb_string_free": (None, [C.POINTER(cb_string)]),
        "cb_binary_open": (C.c_int, [C.c_char_p, C.POINTER(p)]),
        "cb_binary_close": (None, [p]),
        "cb_binary_format": (C.c_char_p, [p]),
        "cb_binary_arch": (C.c_char_p, [p]),
        "cb_binary_entry": (cb_address, [p]),
        "cb_binary_exports": (C.POINTER(cb_export), [p, C.POINTER(C.c_size_t)]),
        "cb_binary_sections": (C.POINTER(cb_section), [p, C.POINTER(C.c_size_t)]),
        "cb_address_format": (C.c_int, [C.POINTER(cb_address), C.c_char_p, C.c_size_t, C.POINTER(C.c_size_t)]),
        "cb_disasm": (C.c_int, [C.c_char_p, C.c_char_p, C.c_size_t, C.c_uint64, C.c_size_t, C.POINTER(p)]),
        "cb_instructions_data": (C.POINTER(cb_instruction), [p, C.POINTER(C.c_size_t)]),
        "cb_instructions_free": (None, [p]),
        "cb_cpu_create": (C.c_int, [C.c_char_p, C.POINTER(p)]),
        "cb_cpu_free": (None, [p]),
        "cb_cpu_load": (C.c_int, [p, C.c_uint64, C.c_char_p, C.c_size_t]),
        "cb_cpu_set_pc": (C.c_int, [p, C.c_uint64]),
        "cb_cpu_run": (C.c_int, [p, C.c_uint64, C.POINTER(C.c_uint64), C.POINTER(cb_cpu_run_result)]),
        "cb_cpu_reg_get": (C.c_int, [p, C.c_char_p, C.POINTER(C.c_uint64)]),
        "cb_l2_read": (C.c_int, [C.c_char_p, C.c_size_t, C.POINTER(p)]),
        "cb_l2_free": (None, [p]),
        "cb_l2_root": (p, [p]),
        "cb_l2_node_kind": (C.c_char_p, [p]),
        "cb_l2_node_name": (C.c_char_p, [p]),
        "cb_l2_node_child_count": (C.c_size_t, [p]),
        "cb_l2_node_child": (p, [p, C.c_size_t]),
        "cb_l2_write": (C.c_int, [p, p, C.POINTER(cb_string)]),
    }
    for name, (restype, argtypes) in table.items():
        f = getattr(lib, name)
        f.restype, f.argtypes = restype, argtypes
    return lib


class SdkError(Exception):
    pass


def main():
    ap = argparse.ArgumentParser(description="the CodeBreaker SDK from Python (ctypes)")
    ap.add_argument("file")
    ap.add_argument("--sdk", help="the SDK's install prefix (its bin/ holds cbsdk.dll)")
    ap.add_argument("--state", help="a state folder (cb_init_options.state_dir)")
    args = ap.parse_args()
    if args.sdk:
        bin_dir = os.path.join(args.sdk, "bin")
        os.add_dll_directory(bin_dir)
        os.environ["PATH"] = bin_dir + os.pathsep + os.environ.get("PATH", "")   # (the engines cbsdk.dll loads by name)
        lib = C.CDLL(os.path.join(bin_dir, "cbsdk.dll"))
    else:
        lib = C.CDLL("cbsdk.dll")
    cb = declare(lib)

    def check(status, what):
        if status != CB_OK:
            raise SdkError(f"{what} failed: {cb.cb_status_name(status).decode()}: {cb.cb_last_error().decode()}")

    print(f"cbsdk {cb.cb_version_string().decode()} from Python, through ctypes")
    options = cb_init_options(C.sizeof(cb_init_options), None, args.state.encode() if args.state else None)
    check(cb.cb_init(C.byref(options)), "cb_init")
    try:
        # binary.h: open a file, its exports
        binary = C.c_void_p()
        check(cb.cb_binary_open(args.file.encode(), C.byref(binary)), "cb_binary_open")
        n = C.c_size_t()
        exports = cb.cb_binary_exports(binary, C.byref(n))
        print(f"{os.path.basename(args.file)}: {cb.cb_binary_format(binary).decode()}, {cb.cb_binary_arch(binary).decode()}, {n.value} exports")
        text = C.create_string_buffer(32)
        for i in range(min(n.value, 5)):
            check(cb.cb_address_format(C.byref(exports[i].address), text, 32, None), "cb_address_format")
            print(f"  {exports[i].ordinal:3}  {text.value.decode():12} {exports[i].name.decode()}")

        # disasm.h: the entry point's first instructions, read from the section that holds it
        entry = cb.cb_binary_entry(binary)
        sections = cb.cb_binary_sections(binary, C.byref(n))
        for i in range(n.value):
            s = sections[i]
            if s.address.offset <= entry.offset < s.address.offset + s.file_size:
                with open(args.file, "rb") as f:
                    f.seek(s.file_offset + entry.offset - s.address.offset)
                    code = f.read(64)
                listing = C.c_void_p()
                check(cb.cb_disasm(cb.cb_binary_arch(binary), code, len(code), entry.offset, 4, C.byref(listing)), "cb_disasm")
                count = C.c_size_t()
                ins = cb.cb_instructions_data(listing, C.byref(count))
                print(f"entry point, in {s.name.decode()}:")
                for k in range(count.value):
                    print(f"  {ins[k].address:08x}  {ins[k].mnemonic.decode():8} {ins[k].operands.decode()}")
                cb.cb_instructions_free(listing)
                break
        cb.cb_binary_close(binary)

        # emulate.h: a Z80 program run to its HALT
        cpu = C.c_void_p()
        check(cb.cb_cpu_create(b"z80", C.byref(cpu)), "cb_cpu_create")
        program = bytes([0x3E, 0x05, 0x3D, 0x20, 0xFD, 0x76])   # LD A,5 / loop: DEC A / JR NZ,loop / HALT
        check(cb.cb_cpu_load(cpu, 0, program, len(program)), "cb_cpu_load")
        check(cb.cb_cpu_set_pc(cpu, 0), "cb_cpu_set_pc")
        halt = C.c_uint64(5)
        result = cb_cpu_run_result()
        check(cb.cb_cpu_run(cpu, 1000, C.byref(halt), C.byref(result)), "cb_cpu_run")
        a = C.c_uint64()
        check(cb.cb_cpu_reg_get(cpu, b"A", C.byref(a)), "cb_cpu_reg_get")
        print(f"z80: {result.steps} steps to the HALT, A = {a.value}")
        cb.cb_cpu_free(cpu)

        # l2.h: a document read from JSON, walked, and written back
        document = b'{"node": "Block", "stmts": [{"node": "Return", "expr": {"node": "Lit", "type": {"kind": "i32"}, "value": 42}}]}'
        doc = C.c_void_p()
        check(cb.cb_l2_read(document, len(document), C.byref(doc)), "cb_l2_read")

        def walk(node, depth):
            name = cb.cb_l2_node_name(node).decode()
            print("  " + "  " * depth + cb.cb_l2_node_kind(node).decode() + (" " + name if name else ""))
            for k in range(cb.cb_l2_node_child_count(node)):
                walk(cb.cb_l2_node_child(node, k), depth + 1)

        print("an L2 document:")
        walk(cb.cb_l2_root(doc), 0)
        out = cb_string()
        check(cb.cb_l2_write(doc, None, C.byref(out)), "cb_l2_write")
        print(f"  written back as {out.size} bytes of JSON")
        cb.cb_string_free(C.byref(out))
        cb.cb_l2_free(doc)
    except SdkError as e:
        print(f"FromPython: {e}", file=sys.stderr)
        cb.cb_shutdown()
        return 1
    cb.cb_shutdown()
    return 0


if __name__ == "__main__":
    sys.exit(main())
