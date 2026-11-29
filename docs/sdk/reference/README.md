# The CodeBreaker SDK reference

Made from the comments of `include/cb` by `tools\sdk\reference.cmd` (src/sdk/reference.cpp); do not edit these pages, edit the headers. The design is [docs/SDK_DESIGN.md](../../SDK_DESIGN.md); the samples are in [samples/](../../../samples/).

## Headers

- [binary.h](binary_h.md): open any file CodeBreaker reads: its format, processor, sections, imports, exports, resources, symbols and functions.
- [cb.h](cb_h.md): the CodeBreaker SDK: the version, starting and stopping the library, errors, strings and the handle types.
- [decompile.h](decompile_h.md): a function or a whole module as C.
- [disasm.h](disasm_h.md): the instructions of any processor CodeBreaker has a description of.
- [emulate.h](emulate_h.md): a CPU from its description: memory, registers, stepping, running, tracing.
- [judge.h](judge_h.md): whether the rebuilt functions behave as the original's: each function decompiled, built with its lane's toolchain and run beside the original in the emulator, and the verdict kept.
- [l2.h](l2_h.md): L2, CodeBreaker's one intermediate form: a function the decompiler lifted, or any L2 document, as a tree to walk.
- [translate.h](translate_h.md): a source file in one language translated into another through L2, and proved: both programs built, run and compared.
- [version.h](version_h.md): the CodeBreaker SDK's version, as macros only (the resource compiler reads this file too).
- [cb.hpp](cb_hpp.md): the CodeBreaker SDK for C++: the C interface (cb.h, binary.h, disasm.h, decompile.h, judge.h, l2.h, translate.h, emulate.h) with RAII handles, std::string_view and std::span, and errors as exceptions. Header only, C++20; it adds nothing to a call but the check of its status.

## Everything, by name

| Name | Kind | Header | Since | Summary |
|---|---|---|---|---|
| [CB_DECOMPILE_OPTIONS_INIT](decompile_h.md#cb_decompile_options_init) | macro | decompile.h | 0.1 | The defaults of cb_decompile_options. |
| [CB_INIT_OPTIONS_INIT](cb_h.md#cb_init_options_init) | macro | cb.h | 0.1 | The defaults of cb_init_options. |
| [CB_JUDGE_OPTIONS_INIT](judge_h.md#cb_judge_options_init) | macro | judge.h | 0.3 | The defaults of cb_judge_options. |
| [CB_SDK_MAKE_VERSION](version_h.md#cb_sdk_make_version) | macro | version.h | 0.1 | A version as one number, (major << 16) \| (minor << 8) \| patch, which compares as versions do. |
| [CB_SDK_VERSION](version_h.md#cb_sdk_version) | macro | version.h | 0.1 | The version of the headers as one number; compare it with cb_version(), the library's. |
| [CB_SDK_VERSION_MAJOR](version_h.md#cb_sdk_version_major) | macro | version.h | 0.1 | The major version of the headers this program is compiled against. |
| [CB_SDK_VERSION_MINOR](version_h.md#cb_sdk_version_minor) | macro | version.h | 0.1 | The minor version of the headers. |
| [CB_SDK_VERSION_PATCH](version_h.md#cb_sdk_version_patch) | macro | version.h | 0.1 | The patch version of the headers. |
| [CB_SDK_VERSION_STRING](version_h.md#cb_sdk_version_string) | macro | version.h | 0.1 | The version of the headers as text, "major.minor.patch". |
| [CB_TRANSLATE_OPTIONS_INIT](translate_h.md#cb_translate_options_init) | macro | translate.h | 0.3 | The defaults of cb_translate_options. |
| [CB_VERDICT_CLASSES](judge_h.md#cb_verdict_classes) | macro | judge.h | 0.3 | How many cb_verdict_class values there are (the size of cb_judge_info.by_class). |
| [CB_WORK_INIT](cb_h.md#cb_work_init) | macro | cb.h | 0.2 | The defaults of cb_work (no progress, no token). |
| [cb_address](binary_h.md#cb_address) | type | binary.h | 0.1 | A place in a binary's address space. |
| [cb_address_format](functions/cb_address_format.md) | function | binary.h | 0.1 | An address as text, into a caller-owned buffer: "0x10001000", "3:01a4", "1234:0010", "1:00001000", "" for none. |
| [cb_address_style](binary_h.md#cb_address_style) | enum | binary.h | 0.1 | How a cb_address is to be read. |
| [cb_arch](disasm_h.md#cb_arch) | type | disasm.h | 0.1 | One processor CodeBreaker knows. |
| [cb_arch_find](functions/cb_arch_find.md) | function | disasm.h | 0.1 | The processor a name or one of its aliases names, compared without case ("I386" is "x86-32"). |
| [cb_arch_list](functions/cb_arch_list.md) | function | disasm.h | 0.1 | Every processor CodeBreaker knows, in a fixed order. |
| [cb_binary](cb_h.md#cb_binary) | type | cb.h | 0.1 | An open file of any format CodeBreaker reads (binary.h). Opaque; cb_binary_open makes one, cb_binary_close frees it. |
| [cb_binary_analyze](functions/cb_binary_analyze.md) | function | binary.h | 0.2 | Find the binary's functions by reading its code, and add them to the list cb_binary_function gives. |
| [cb_binary_arch](functions/cb_binary_arch.md) | function | binary.h | 0.1 | The processor the file's code is for, by the name cb_disasm takes ("x86-32", "x86-16", "ppc", "a64" ...). |
| [cb_binary_close](functions/cb_binary_close.md) | function | binary.h | 0.1 | Free a binary, its functions and every record and string it gave. |
| [cb_binary_entry](functions/cb_binary_entry.md) | function | binary.h | 0.1 | Where the program starts. |
| [cb_binary_exports](functions/cb_binary_exports.md) | function | binary.h | 0.1 | Everything the binary exports, in the order of its export table. |
| [cb_binary_format](functions/cb_binary_format.md) | function | binary.h | 0.1 | What the file is: "PE", "NE", "LE", "LX", "W3", "MZ" for an executable, else the format line of what it was |
| [cb_binary_function](functions/cb_binary_function.md) | function | binary.h | 0.1 | One of the binary's functions, in address order. |
| [cb_binary_function_at](functions/cb_binary_function_at.md) | function | binary.h | 0.1 | The function that starts at an address: one the binary lists, else a new one named sub_<address>, added to |
| [cb_binary_function_count](functions/cb_binary_function_count.md) | function | binary.h | 0.1 | How many functions the binary lists: its entry point and the exports that are code, and after |
| [cb_binary_function_find](functions/cb_binary_function_find.md) | function | binary.h | 0.1 | The function with this name (an export's name, "entry"), compared exactly. |
| [cb_binary_image_base](functions/cb_binary_image_base.md) | function | binary.h | 0.1 | Where the executable asks to be loaded (a PE's image base); 0 for a format without one. |
| [cb_binary_imports](functions/cb_binary_imports.md) | function | binary.h | 0.1 | Every function the binary imports, module by module, in the order the file lists them. |
| [cb_binary_kind](functions/cb_binary_kind.md) | function | binary.h | 0.1 | The lane that reads the file ("pe", "ne", "le", "dos"), or the family of a file that is not an executable. |
| [cb_binary_open](functions/cb_binary_open.md) | function | binary.h | 0.1 | Open a file and read what it is. |
| [cb_binary_open_memory](functions/cb_binary_open_memory.md) | function | binary.h | 0.2 | Open a file that is in memory (a download, a member of an archive) and read what it is, as cb_binary_open does. |
| [cb_binary_path](functions/cb_binary_path.md) | function | binary.h | 0.1 | The path the binary was opened from. |
| [cb_binary_resources](functions/cb_binary_resources.md) | function | binary.h | 0.2 | Every resource of the binary, type by type, in the order of its resource table (an LE's are not read yet). |
| [cb_binary_sections](functions/cb_binary_sections.md) | function | binary.h | 0.1 | The binary's sections, in the order the file lists them. |
| [cb_binary_size](functions/cb_binary_size.md) | function | binary.h | 0.1 | The file's size in bytes. |
| [cb_binary_symbols](functions/cb_binary_symbols.md) | function | binary.h | 0.2 | The names the file gives places: its exports, its imports, its entry point, in that order. |
| [cb_cancel](cb_h.md#cb_cancel) | type | cb.h | 0.2 | A token that asks long calls to stop. Opaque; cb_cancel_create makes one, cb_cancel_free frees it. |
| [cb_cancel_create](functions/cb_cancel_create.md) | function | cb.h | 0.2 | A new token, not yet asking anything to stop. |
| [cb_cancel_free](functions/cb_cancel_free.md) | function | cb.h | 0.2 | Free a token. |
| [cb_cancel_request](functions/cb_cancel_request.md) | function | cb.h | 0.2 | Ask every call that was given this token to stop. A call sees it at its next step and returns |
| [cb_cancel_requested](functions/cb_cancel_requested.md) | function | cb.h | 0.2 | Whether cb_cancel_request was called on the token. |
| [cb_cpu](emulate_h.md#cb_cpu) | type | emulate.h | 0.3 | One emulated processor with its memory. Opaque; cb_cpu_create makes one, cb_cpu_free frees it. |
| [cb_cpu_arch](functions/cb_cpu_arch.md) | function | emulate.h | 0.3 | The name of the processor the CPU is. |
| [cb_cpu_create](functions/cb_cpu_create.md) | function | emulate.h | 0.3 | A CPU of a processor that has a description, at rest: memory all 0, registers all 0. |
| [cb_cpu_free](functions/cb_cpu_free.md) | function | emulate.h | 0.3 | Free a CPU and its memory. |
| [cb_cpu_load](functions/cb_cpu_load.md) | function | emulate.h | 0.3 | Put bytes into memory (the processor's code space), as a ROM or a program is loaded: no watch is told. |
| [cb_cpu_pc](functions/cb_cpu_pc.md) | function | emulate.h | 0.3 | The address of the next instruction. |
| [cb_cpu_read](functions/cb_cpu_read.md) | function | emulate.h | 0.3 | Copy bytes out of memory (the code space). |
| [cb_cpu_reg_get](functions/cb_cpu_reg_get.md) | function | emulate.h | 0.3 | A register's value (a part such as "AX" or "F" reads its part of the bigger one). |
| [cb_cpu_reg_set](functions/cb_cpu_reg_set.md) | function | emulate.h | 0.3 | Set a register. |
| [cb_cpu_registers](functions/cb_cpu_registers.md) | function | emulate.h | 0.3 | Every register the CPU has (those of at most 8 bytes that are not part of a bigger one), in the description's order. |
| [cb_cpu_run](functions/cb_cpu_run.md) | function | emulate.h | 0.3 | Run up to max_steps instructions, stopping early at an address, a bad instruction or an error. |
| [cb_cpu_run_result](emulate_h.md#cb_cpu_run_result) | type | emulate.h | 0.3 | What a run did. |
| [cb_cpu_set_pc](functions/cb_cpu_set_pc.md) | function | emulate.h | 0.3 | Where the next instruction is. |
| [cb_cpu_step](functions/cb_cpu_step.md) | function | emulate.h | 0.3 | Run one instruction. |
| [cb_cpu_steps](functions/cb_cpu_steps.md) | function | emulate.h | 0.3 | How many instructions the CPU has run since it was made. |
| [cb_cpu_stop](emulate_h.md#cb_cpu_stop) | enum | emulate.h | 0.3 | Why a step or a run ended. |
| [cb_cpu_trace](functions/cb_cpu_trace.md) | function | emulate.h | 0.3 | Be told of each instruction as it runs. A trace makes a run go one instruction at a time (slower). |
| [cb_cpu_trace_fn](emulate_h.md#cb_cpu_trace_fn) | callback | emulate.h | 0.3 | Told after each instruction runs, with its address (cb_cpu_pc is then the next one's). |
| [cb_cpu_watch_writes](functions/cb_cpu_watch_writes.md) | function | emulate.h | 0.3 | Be told of each write to memory (an I/O port, a screen, a variable). The write still goes to memory. |
| [cb_cpu_write_fn](emulate_h.md#cb_cpu_write_fn) | callback | emulate.h | 0.3 | Told of each write an instruction makes to memory: the space as the description names it ("RAM", "ram", |
| [cb_decompile_options](decompile_h.md#cb_decompile_options) | type | decompile.h | 0.1 | How a decompile call works. Make one with CB_DECOMPILE_OPTIONS_INIT. |
| [cb_decompiler_check](functions/cb_decompiler_check.md) | function | decompile.h | 0.1 | Whether the decompiler can run: its program and its processor descriptions are where the data root says. |
| [cb_disasm](functions/cb_disasm.md) | function | disasm.h | 0.1 | Read instructions from bytes. |
| [cb_export](binary_h.md#cb_export) | type | binary.h | 0.1 | One function or value the binary exports. |
| [cb_file_translate](functions/cb_file_translate.md) | function | translate.h | 0.3 | Translate one source file and prove the result. |
| [cb_flow](disasm_h.md#cb_flow) | enum | disasm.h | 0.1 | How control leaves an instruction, as its description says. |
| [cb_function](cb_h.md#cb_function) | type | cb.h | 0.1 | One function of an open binary (binary.h, decompile.h). Opaque; owned by its binary, valid until it is closed. |
| [cb_function_address](functions/cb_function_address.md) | function | binary.h | 0.1 | Where the function starts. |
| [cb_function_binary](functions/cb_function_binary.md) | function | binary.h | 0.1 | The binary the function belongs to. |
| [cb_function_decompile](functions/cb_function_decompile.md) | function | decompile.h | 0.1 | One function as C. |
| [cb_function_name](functions/cb_function_name.md) | function | binary.h | 0.1 | The function's name ("LZCopy", "entry", "sub_10001000"). |
| [cb_function_verdict](functions/cb_function_verdict.md) | function | judge.h | 0.3 | The verdict of one function, judging its module first when this binary has not been judged yet. |
| [cb_import](binary_h.md#cb_import) | type | binary.h | 0.1 | One function the binary imports. |
| [cb_init](functions/cb_init.md) | function | cb.h | 0.1 | Set the library up. Call it once before any other call that does work; each cb_init is matched by a cb_shutdown. |
| [cb_init_options](cb_h.md#cb_init_options) | type | cb.h | 0.1 | How cb_init sets the library up. Make one with CB_INIT_OPTIONS_INIT and change what you need. |
| [cb_instruction](disasm_h.md#cb_instruction) | type | disasm.h | 0.1 | One instruction. |
| [cb_instructions](cb_h.md#cb_instructions) | type | cb.h | 0.1 | The instructions one cb_disasm call read (disasm.h). Opaque; cb_instructions_free frees it. |
| [cb_instructions_data](functions/cb_instructions_data.md) | function | disasm.h | 0.1 | The instructions one cb_disasm call read, in address order. |
| [cb_instructions_free](functions/cb_instructions_free.md) | function | disasm.h | 0.1 | Free a list of instructions and every string in it. |
| [cb_judge_info](judge_h.md#cb_judge_info) | type | judge.h | 0.3 | What cb_module_judge found. |
| [cb_judge_options](judge_h.md#cb_judge_options) | type | judge.h | 0.3 | How a judge call works. Make one with CB_JUDGE_OPTIONS_INIT. |
| [cb_l2_category](l2_h.md#cb_l2_category) | enum | l2.h | 0.3 | What a node is. |
| [cb_l2_doc](l2_h.md#cb_l2_doc) | type | l2.h | 0.3 | An L2 document (l2.h). Opaque; cb_l2_open_function or cb_l2_read makes one, cb_l2_free frees it. |
| [cb_l2_free](functions/cb_l2_free.md) | function | l2.h | 0.3 | Free a document and every node record of it. |
| [cb_l2_node](l2_h.md#cb_l2_node) | type | l2.h | 0.3 | One node of an L2 document. Opaque; owned by its document, valid until it is freed. |
| [cb_l2_node_category](functions/cb_l2_node_category.md) | function | l2.h | 0.3 | Whether the node is a declaration, a statement or an expression. |
| [cb_l2_node_child](functions/cb_l2_node_child.md) | function | l2.h | 0.3 | One node this node holds, in source order. |
| [cb_l2_node_child_count](functions/cb_l2_node_child_count.md) | function | l2.h | 0.3 | How many nodes this node holds (in the slots a walk follows). |
| [cb_l2_node_kind](functions/cb_l2_node_kind.md) | function | l2.h | 0.3 | The node's kind as L2 spells it ("MethodDecl", "Block", "If", "Binary", "Call", "Name", "Literal" ...). |
| [cb_l2_node_line](functions/cb_l2_node_line.md) | function | l2.h | 0.3 | The line of the source the node is on (a front end that reads source), or 0 when it has none (a decompiled function). |
| [cb_l2_node_name](functions/cb_l2_node_name.md) | function | l2.h | 0.3 | The name the node declares or uses: a function's, a parameter's, a local's, a called function's, a field's. |
| [cb_l2_node_type](functions/cb_l2_node_type.md) | function | l2.h | 0.3 | The type of an expression (or of what a declaration declares, where L2 keeps one on the node), as L2 writes it |
| [cb_l2_open_function](functions/cb_l2_open_function.md) | function | l2.h | 0.3 | The L2 document the decompiler made of one function: the tree its C is written from. |
| [cb_l2_read](functions/cb_l2_read.md) | function | l2.h | 0.3 | An L2 document from its JSON text (what cb_l2_write gives, or any front end of CodeBreaker writes). |
| [cb_l2_root](functions/cb_l2_root.md) | function | l2.h | 0.3 | The document's root node (for a decompiled function, its declaration). |
| [cb_l2_write](functions/cb_l2_write.md) | function | l2.h | 0.3 | A document, or one node and everything under it, as L2 JSON (two-space indented). |
| [cb_language](translate_h.md#cb_language) | type | translate.h | 0.3 | One language CodeBreaker reads or writes. |
| [cb_language_list](functions/cb_language_list.md) | function | translate.h | 0.3 | Every language, in a fixed order. |
| [cb_last_error](functions/cb_last_error.md) | function | cb.h | 0.1 | What the last call on this thread that failed said: what failed, on which input, and what to do. |
| [cb_module_decompile](functions/cb_module_decompile.md) | function | decompile.h | 0.1 | Every function of a binary as the text of one .c file. |
| [cb_module_info](decompile_h.md#cb_module_info) | type | decompile.h | 0.1 | What cb_module_decompile made. |
| [cb_module_judge](functions/cb_module_judge.md) | function | judge.h | 0.3 | Judge every function of a binary, or read what the store kept of an earlier run. |
| [cb_progress_fn](cb_h.md#cb_progress_fn) | callback | cb.h | 0.2 | Told how far a long call is. `step` names what it is doing ("decompile", "build", "judge", "analyze"); `done` of |
| [cb_register](emulate_h.md#cb_register) | type | emulate.h | 0.3 | One register of a CPU. |
| [cb_resource](binary_h.md#cb_resource) | type | binary.h | 0.2 | One resource of a PE or an NE (a dialog, an icon, the version information ...). |
| [cb_section](binary_h.md#cb_section) | type | binary.h | 0.1 | A section of a PE, a segment of an NE, an object of an LE, the program of a DOS file. |
| [cb_shutdown](functions/cb_shutdown.md) | function | cb.h | 0.1 | Undo one cb_init. The last one frees what the library made (the decompiler and its caches). |
| [cb_status](cb_h.md#cb_status) | enum | cb.h | 0.1 | What a call did. CB_OK is 0; every other value is a failure, and cb_last_error() says what failed and what to do. |
| [cb_status_name](functions/cb_status_name.md) | function | cb.h | 0.1 | The name of a status ("CB_ERROR_NOT_FOUND"), for logs. |
| [cb_string](cb_h.md#cb_string) | type | cb.h | 0.1 | Text the library made for the caller: data is NUL-terminated UTF-8, size its length without the NUL. |
| [cb_string_free](functions/cb_string_free.md) | function | cb.h | 0.1 | Free a cb_string the library made, and set it to {NULL, 0}. |
| [cb_symbol](binary_h.md#cb_symbol) | type | binary.h | 0.2 | A name the file gives a place: what a disassembly or a debugger shows for an address. |
| [cb_symbol_kind](binary_h.md#cb_symbol_kind) | enum | binary.h | 0.2 | What a cb_symbol names. |
| [cb_translate_options](translate_h.md#cb_translate_options) | type | translate.h | 0.3 | How cb_file_translate works. Make one with CB_TRANSLATE_OPTIONS_INIT. |
| [cb_translate_path](translate_h.md#cb_translate_path) | type | translate.h | 0.3 | One translation wired end to end. |
| [cb_translate_path_list](functions/cb_translate_path_list.md) | function | translate.h | 0.3 | Every path, in a fixed order. |
| [cb_translation](translate_h.md#cb_translation) | type | translate.h | 0.3 | What cb_file_translate did. Opaque; cb_translation_free frees it. |
| [cb_translation_checked](functions/cb_translation_checked.md) | function | translate.h | 0.3 | When it agrees, what was run beside what, in a sentence. |
| [cb_translation_detail](functions/cb_translation_detail.md) | function | translate.h | 0.3 | Why it did not agree, or the first difference. |
| [cb_translation_files](functions/cb_translation_files.md) | function | translate.h | 0.3 | What was written into the out folder, relative to it, with / between folders. |
| [cb_translation_free](functions/cb_translation_free.md) | function | translate.h | 0.3 | Free a translation (the files it wrote stay). |
| [cb_translation_verdict](functions/cb_translation_verdict.md) | function | translate.h | 0.3 | How the translation ended. |
| [cb_translation_verdict_kind](translate_h.md#cb_translation_verdict_kind) | enum | translate.h | 0.3 | How a translation ended. |
| [cb_verdict](judge_h.md#cb_verdict) | type | judge.h | 0.3 | What the judge said of one function. |
| [cb_verdict_class](judge_h.md#cb_verdict_class) | enum | judge.h | 0.3 | What the judge found of a function, best first. |
| [cb_version](functions/cb_version.md) | function | cb.h | 0.1 | The version of the library that is loaded, as CB_SDK_MAKE_VERSION makes it. |
| [cb_version_string](functions/cb_version_string.md) | function | cb.h | 0.1 | The version of the library that is loaded, as text ("0.1.0"). |
| [cb_work](cb_h.md#cb_work) | type | cb.h | 0.2 | How a long call reports and stops. Make one with CB_WORK_INIT and set what you need. |
