[Documentation](../README.md) / Guides

# Naming functions

Where a function's name comes from, how it spreads between modules, how a name is **proposed** before a person accepts it, and why naming
never changes what the judge decides. A name must be true and must move nothing the judge sees, so a proposal is kept apart from the names
until accepted, records where it came from and how sure it is, and is proven not to change the judge's input.

**Jump to:** [Sources](#where-a-name-comes-from) · [Spreading](#how-a-name-spreads) · [Proposals](#proposed-names) · [Rules](#the-rules) ·
[Judge](#why-the-judge-does-not-change) · [Results](#results) · [Limits](#limits)

## Where a name comes from

`Namer::of_module` (`subsystems/Symbols.Naming/src/names.cpp`) gives each function the first of these that has one, and `codebreaker names
<module>` says which:

| Order | Source | What it is |
|---|---|---|
| 1 | `export` | the module's export table |
| 2 | `named body (...)` | a name given to this function's body by hand (`names --set`, MCP `name_function`) or by an accepted proposal |
| 3 | accepted proposal | one for a function too small to have a body |
| 4 | `debug symbols (X.SYM)` or `(X.DBG)`, `ordinal table (...)`, run-time type information, `entry` | what the module and its symbol files say, used only where shown to be for this build |
| 5 | `runtime library: ...` | the library function its bytes are |
| 6 | `the same body in <module>` | another module's name for the same body |
| 7 | `(none)` | `sub_<address>`: a placeholder |

Symbol files are looked for by the module's name in the `reference` folder of the settings, folders inside it too. A `.SYM` file is used where the
module's exports sit at the places it gives them; a `.DBG` file (Windows NT's, on its CDs under `SUPPORT\DEBUG`) where it holds the module's own link
time. Windows 2000's `.DBG` files keep their names in a `.PDB` beside them, which is read too when its signature is the one the `.DBG` gives. A `.DBG` file also lists the object files the module was linked from, so the C written for it is split into the files its makers had
(`subsystems/Symbols/src/names_symbols.cpp`, `read_dbg`).

### Names made up for the C

The readable C of a 32-bit Windows program (`convert`, `decompile`) has no `sub_<address>` in it: `source::plain_names` (`subsystems/Source/src/plain_names.cpp`)
calls a function that nothing names after what the code shows, the best evidence first:

| Name | Because the function |
|---|---|
| `print_format`, `format_to` | takes a text with `%` in it, and arguments after it |
| `msg_<Words>` | uses that text |
| `do_<Function>_<Function>` | calls those functions of Windows |
| `<Caller>_part2`, `<Caller>_helper1` | is called by that function only, or first of all |
| `callback1` | is not called by name; its address is in a table or passed on |
| `program_entry`, `dll_entry` | is where Windows starts the program |
| `not_called1` | is not called at all |

These are not proposals and not facts: they are only in the text of the C, a comment over each says that it is made up, from what, and at which address the
function is, and neither the judge nor the names kept for a module see them. Variables are treated alike (`subsystems/Source/src/plain_data.cpp`): the name in a `.DBG` file,
else the parameter they are passed as (`g_FileName`), the function that uses them (`WinMain_data`), or `shared_<address>` and `table_<address>`. What they hold at the start is in
`<program>_data.c`.

## How a name spreads

The same function is linked into many modules. A function's **body** is a digest of its bytes with everything the linker fills in left out
(addresses inside the module, calls and jumps out), so it is the same wherever the code sits (`subsystems/Symbols/src/names_bodies.cpp`).
Bodies under 24 bytes or with fewer than six instructions of their own have no digest.

The knowledge base (`<state>/db/knowledge.v2.sqlite`, `kernel/Core.Knowledge`) keeps `body` (a function's body in one module, with the
module's own name) and `body_name` (a name given to a body, read by every module holding it, never dropped). Naming a function writes
`body_name`. `names`, the source writer and `compare` (which carries names between builds) read them. The writer replaces a `sub_...`
placeholder only after the module is reconstructed and judged, and only where the name is free (`plan_names` in
`subsystems/Source/src/module_writer.cpp`).

## Proposed names

A proposal (`store::Proposal`) has: module hash and function key; a `name` (identifier, `::` allowed, unique in the module); a one-line
`description`; `source`; the `rule` that made it (`import-wrapper`, `string-reference`, `function-forward`, `callback-role` or `assistant`);
`confidence` in percent; one line of `evidence`; the body digest if any; and `state` (`proposed`, `accepted`, `rejected`). Proposals are kept
in the knowledge base **apart from `body_name`**, so nothing that reads names sees them.

- **Accepting** puts the name on the body (so on every module with it), or keeps it in the proposal record for a function with no body. A
  name another function already has is refused.
- **Rejecting** keeps the record, and the rules don't propose it again.
- A rule replaces its own earlier proposals, never an assistant's, an accepted or a rejected one.
- Under 80% (`kReviewBelow`) a person reviews it; `--accept all` takes only 80% and over, or `--min-confidence`.

### Commands

`codebreaker names MODULE ...`:

| Option | What it does |
|---|---|
| `--propose` | run the rules over the unnamed functions and store what they find |
| `--packets [--c] [--limit N]` | one JSON line of evidence per unnamed function (address, digest, size, calls, callers, strings, first 48 instructions, C with `--c`, any proposal) |
| `--suggest ADDRESS NAME --describe TEXT --confidence N`, `--suggest-file FILE` | store an assistant's proposals |
| `--proposals`, `--review` | list all, or those waiting under 80% |
| `--accept ADDRESS`, `--accept all [--min-confidence N]`, `--accept-sure` | promote to names |
| `--reject ADDRESS` | turn down |
| `--set ADDRESS NAME` | name a body directly |
| `--measure [--rules basic]` | score the rules against the module's own names |

MCP: `proposals`, `propose_name` (not offered over `--public`), and `proposed` in `names` rows ([MCP](mcp.md)).

## The rules

Rules propose only where the code says the name outright. No AI is in them.

| Rule | When | Name | Confidence |
|---|---|---|---|
| `import-wrapper` | the frame, argument moves, one call or jump through an import, the return | `<Import>_thunk` | 90% if it doesn't touch its arguments, 80% if it passes them on |
| `string-reference` | a message it uses opens with a function's name (`LZInit: bad header`), all such agree, and it calls no import of that name | that name | 50% |
| `function-forward` | it only passes its arguments to one named function of the module | `<Target>_thunk` | 70% |
| `callback-role` | the module hands its address to the Windows API | what the API calls that argument | 70 to 85% |

`_thunk` keeps a name from clashing with the import's own declaration. Imports by number that no table names give no name. A chain resolves
one link per `--propose`, after accepting.

`callback-role` reads the arguments pushed before each import call and the `WNDCLASS` filled before `RegisterClass*` (32-bit only); places
that disagree give nothing.

| Handed to | Name | Confidence |
|---|---|---|
| `RegisterClass*`, class name constant | `<Class>WndProc` (`<Class>Proc` if the class ends `Wnd` or `Window`) | 85% |
| `RegisterClass*`, otherwise | `WndProc` | 75% |
| `DialogBoxParam`, `CreateDialogParam` | `<Title>DlgProc`, else `<Template>DlgProc` or `Dialog<id>Proc` | 80 to 85% |
| `SetWindowsHookEx` | the SDK's name for the hook (`KeyboardProc`, `CBTProc` ...) | 80% |
| `SetWindowLong(GWL_WNDPROC)`, `SetClassLong(GCL_WNDPROC)` | `SubclassWndProc`, `ClassWndProc` | 75% |
| `CreateThread`, `SetTimer`, `EnumWindows` ... (a table of 38 APIs) | `ThreadProc`, `TimerProc`, `EnumWindowsProc` ... | 80% |

A rule that can't be shown right is not shipped: an `<Import>_wrapper` rule for small functions whose only call is one import was wrong in 62
of 64 cases on the exports of shell32, winmm, comctl32 and user32.

## Why the judge does not change

1. **By construction.** The judge's inputs are the module's bytes and the decompiler's output. The decompiler sits below naming in the
   layers, so it cannot include the namer; verification runs before the writer applies names; proposals never reach `body_name` until
   accepted.
2. **A test**, `naming.names.accepting_a_name_changes_what_names_shows_and_nothing_the_judge_reads`, proposes and accepts every proposal on
   `LZEXPAND.DLL` and `LZ32.DLL` and checks that body digests, analysis facts and the judge side's namer are unchanged and that `names`
   changes exactly for the proposed functions.
3. **Measured:** `measure` before and after accepting gives the same verdicts.

## Results

Measured in November 2026, not again since.

- **First rules** (11-14, all `import-wrapper`), proposals / unnamed: lz32 5/10, user32 40/71, gdi32 37/493, ole32 88/2,046, winmm 24/140,
  version 19/24; the 16-bit modules and kernel32 got none (each 16-bit function starts with the Windows prolog and keeps its data segment,
  so it is no wrapper). `measure` on lz32 before and after accepting 5: 39 judged, 17 equivalent, 3 divergent, 19 no-compile both times,
  all 447 database rows byte-identical.
- **Scored against modules' own names** (11-18, `--measure`; *related* = one name contains the other after dropping suffix, underscore and
  stdcall decoration):

  | Module | Names it gives | Proposed | Related |
  |---|---:|---:|---:|
  | kernel32 | 506 | 13 | 10 (77%) |
  | ole32 | 160 | 3 | 3 (100%) |
  | user32 | 427 | 5 | 1 (20%; `function-forward` 0 of 4) |
  | gdi32 | 274 | 2 | 1 (50%) |
  | comctl32, winmm, shell32, lz32 | 125, 180, 76, 12 | 0 | |

  The numbers are small because the ground truth is the exported API, and exports are rarely wrappers.
- **Callback rule** (11-26): 45 more proposals on eight Windows 95 programs.
- **Assistant pass** (11-26): for notepad.exe an assistant read 56 packets and gave 49 names, the rules 7; all 56 functions then had a name,
  description and source. `measure` before and after: 37 verified, 9 weak, 10 unverified, rows identical but for timestamps.

## Limits

- C++ output names members `f_<offset>` and virtual functions `vf<slot>`; naming doesn't reach them.
- No parameter, local or struct-field names: the decompiler would need a verdict-neutral rename per variable.
- Bodies are digested for NE and PE lanes (Win16, Win32, Xbox 360 PE) only; DOS, consoles and others have none.
- No ground truth with private names to measure the rules on internal functions.
- Accepted names are not carried back into a `Converted/` project with a before-and-after check.
