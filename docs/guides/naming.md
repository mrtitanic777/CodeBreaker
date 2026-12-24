[Documentation](../README.md) / Guides

# Naming functions

How CodeBreaker names the functions of a binary: where a name comes from, how it spreads from one module to the next, how a name is
**proposed** before a person accepts it, and why naming never changes what the judge decides. This is track 7 of the
[roadmap](../development/roadmap.md).

Most functions of a stripped binary have no name (`sub_1_0116`). A name is worth having only if it is true and moves nothing the
judge sees. So a proposal is kept apart from the names until a person accepts it, says where it came from and how sure it is, and
is proven to leave the judge's input alone.

## At a glance

| Question | Answer |
|---|---|
| Where does a name come from? | The first of seven sources that has one: export, hand-named body, accepted proposal, symbols, runtime library, same body elsewhere, else `sub_<address>` |
| How does it spread? | A name is kept once per function body (a digest of its bytes), so every module holding that body has it |
| What is a proposal? | A suggested name kept apart from the names until a person accepts it |
| Does it change the judge? | No: by construction, by a unit test, and by measurement |
| Biggest limit | Parameter, local and struct-field names are not done |

**Jump to:** [Where a name comes from](#where-a-name-comes-from) · [How a name spreads](#how-a-name-spreads) ·
[Proposed names](#proposed-names) · [The rules](#the-rules) · [Why the judge does not change](#why-the-judge-does-not-change) ·
[Results](#results) · [Limits](#limits)

## Where a name comes from

`cb::naming::names::Namer::of_module` (`Subsystems/Symbols.Naming/src/names.cpp`) gives every function the first of these that has one, and says which
(the second column of `codebreaker names <module>`):

| Order | Source | What it is |
|---|---|---|
| 1 | `export` | the module's own export table |
| 2 | `named body (...)` | a name given to this function's *body* by hand (`names --set`, MCP `name_function`) or by an accepted proposal |
| 3 | accepted proposal | an accepted proposal of a function too small to have a body |
| 4 | `debug symbols (X.SYM)`, `ordinal table (...)`, `run-time type information`, `entry point` | what the module and its symbol files say, used only where shown to be for this build |
| 5 | `runtime library: ...` | the library function its bytes are (`symbols/runtime_library`, `identify`) |
| 6 | `the same body in <module>` | the name another module gives the same body |
| 7 | `(none)` | `sub_<address>`: a placeholder, not a name |

## How a name spreads

The same function is linked into many modules: the C runtime, helper libraries, the 16- and 32-bit halves of a component. A
function's **body** is recognised by a digest of its bytes with everything the linker fills in left out (addresses inside the
module, calls and jumps out of the function). So the digest is the same wherever the code sits (`body_digest`, `bodies32` and
`bodies16` in `Subsystems/Symbols/src/names_bodies.cpp`).

Bodies shorter than 24 bytes or with fewer than six instructions of their own are everybody's and have no digest.

The knowledge base (`<state>/db/knowledge.v2.sqlite`, `Kernel/Core.Knowledge/src/store.cpp`) keeps two tables:

- `body(module, addr, hash, name, source)`: a function's body in one module, with the name the module itself gives it;
- `body_name(hash, name, source, ts)`: a name given to a body. It is kept once, read back for every module that has the body, and
  never dropped.

`store::BodyStore` (`Kernel/Core.Store/include/store/bodies.hpp`) is the interface the readers use, and `store::KnowledgeBodies` implements it over the
knowledge base. Naming a function (`Namer::set_name`) writes `body_name` for its digest, so every module holding that body has the
name the next time anyone asks.

The names are read by `names` (the command and the MCP tool), by the source writer, and by `compare` when it carries a name from
one build to the next.

The source writer replaces a `sub_...` placeholder with the recovered name only after the module is
reconstructed and judged, and only where the name is free (`plan_names` in `Subsystems/Source/src/module_writer.cpp`; the pipeline is
`Subsystems/Engine/src/pipeline_module.cpp`). The judge reads no names.

## Proposed names

A proposal is a `store::Proposal` (`Kernel/Core.Store/include/store/proposals.hpp`):

| Field | Meaning |
|---|---|
| `module`, `key` | the module's content hash, and the function store's key for the address (`1:0116`, `bfea1123`) |
| `name` | a valid identifier (letters, digits, `_`; `::` between names) that no other function of the module has |
| `description` | one line: what the function does |
| `source` | `proposal` until accepted, then `accepted proposal (<rule>)` |
| `rule` | who made it: `import-wrapper`, `string-reference`, `function-forward`, `callback-role` or `assistant` |
| `confidence` | percent |
| `evidence` | one line of what it rests on (`only jumps to KERNEL32!CloseHandle`) |
| `digest` | the function's body, when it has one |
| `state` | `proposed`, `accepted` or `rejected` |

Proposals live in the knowledge base as pieces `(names, proposal, "<module sha>/<key>")`, **apart from `body_name`**, so nothing that
reads names sees a proposed name. `names` shows an unnamed function as unnamed, with what is proposed beside it.

- **Accepting** promotes a proposal. When the function has a body the name goes on the body, so it holds in every module with that
  body. A function too small to have a body keeps the name in its proposal record (order 3 above). The record stays as the
  provenance. A name another function already has is refused.
- **Rejecting** keeps the record as `rejected`, and the rules do not propose it again.
- A rule replaces its own earlier proposals when it runs again. It never overwrites an assistant's, an accepted one or a rejected one.
- A confidence below 80% (`kReviewBelow` in `Subsystems/Symbols.Naming/include/naming/proposals.hpp`) is shown for a person to accept. `--accept all` takes only
  80% and over, or what `--min-confidence` says.

### Commands

`codebreaker names MODULE ...` (an older command name that still works):

| Option | What it does |
|---|---|
| `--propose` | runs the rules over the unnamed functions, stores what they find, lists and counts it |
| `--packets [--c] [--limit N]` | for each unnamed function, one JSON line of evidence (see below) |
| `--suggest ADDRESS NAME --describe TEXT --confidence N` | stores an assistant's proposal (rule `assistant`); `--suggest-file FILE` stores many (tab-separated lines) |
| `--proposals` | lists proposed, accepted and rejected |
| `--review` | lists the proposals waiting under 80% one by one, and how many `--accept-sure` would take |
| `--accept ADDRESS`, `--accept all [--min-confidence N]`, `--accept-sure` | promote to names |
| `--reject ADDRESS` | turn down |
| `--set ADDRESS NAME` | name a body directly |
| `--measure [--rules basic]` | score the rules against the names the module itself gives (see Results) |

A `--packets` line holds the address, body digest, size, calls, callers, strings, the first 48 instructions, with `--c` its C, and
its proposal if it has one.

MCP: `proposals(module, state?)` lists them, `propose_name(...)` stores one (not offered over `--public`), and rows of `names` carry
`proposed` for an unnamed function that has one. The evidence an assistant needs comes in one call as
`run_command names MODULE --packets --c`. See [MCP](mcp.md).

## The rules

Rules propose only where the code says the name outright. There is no AI in them.

| Rule | When | Name | Confidence |
|---|---|---|---|
| `import-wrapper` | the function is the frame, moves of its arguments, one call or jump through an import, and the return | `<Import>_thunk` | 90% when it does not touch its arguments (`jmp [import]`), 80% when it passes them on |
| `string-reference` | a message the function uses opens with its own name (`LZInit: bad header`); see below | that name | 50% |
| `function-forward` | the function only passes its arguments on to one other function of the module, and that function has a name | `<Target>_thunk` | 70% |
| `callback-role` | the module hands the function's address to the Windows API to be called back | what the API calls that argument | 70 to 85% |

For `string-reference`, the name must read as a function's, all such messages must agree, and the function must not call an import of
that name.

The `_thunk` suffix keeps a name from being the import's own, which the written source would declare twice. Imports by number that no
table names give no name. `function-forward` needs the target's name, so accepting names lets it reach the next link of a chain on
the next `--propose`.

`callback-role` reads the arguments pushed before each call through an import, and the `WNDCLASS` filled in before `RegisterClass*`
(32-bit modules only). Places that disagree on what a function is give no proposal.

| Handed to | Name | Confidence |
|---|---|---|
| `RegisterClass*` with a class name | `<Class>WndProc` (`<Class>Proc` when the class ends in `Wnd` or `Window`) | 85% |
| `RegisterClass*`, class name not a constant | `WndProc` | 75% |
| `DialogBoxParam`, `CreateDialogParam` | `<Title>DlgProc` from the dialog's own title; else `<Template>DlgProc`, `Dialog<id>Proc` | 80 to 85% |
| `SetWindowsHookEx` | the SDK's name for the hook number (`KeyboardProc`, `CBTProc`, ...) | 80% |
| `SetWindowLong(GWL_WNDPROC)`, `SetClassLong(GCL_WNDPROC)` | `SubclassWndProc`, `ClassWndProc` | 75% |
| `CreateThread`, `SetTimer`, `EnumWindows`, ... (a table of 38 APIs) | `ThreadProc`, `TimerProc`, `EnumWindowsProc`, ... | 80% |

A rule that cannot be shown to be right is not shipped. `api-wrapper` ("a small function whose only call is one import is
`<Import>_wrapper`") was built and measured first. On the exports of shell32, winmm, comctl32 and user32 it was wrong in 62 of 64
cases, so it is not in the rule set.

## Why the judge does not change

Three layers, each checked:

1. **By construction.** The judge's inputs are a module's bytes and the decompiler's output. The `decompile` area sits below `naming`
   in the layering ([the SDK rules](../sdk/README.md#the-rules)), so the decompiler cannot include the namer. Verification runs
   before the writer applies names, and proposals never reach `body_name` until accepted.
2. **A unit test**, `naming.names.accepting_a_name_changes_what_names_shows_and_nothing_the_judge_reads`
   (`Subsystems/Symbols.Naming/tests/names_test.cpp`), on the real `LZEXPAND.DLL` and `LZ32.DLL`. It proposes and accepts every proposal.
   - It checks that the body digests, the facts the analyses read of every function, and the namer the judge side uses (one with no
     body store) are identical before and after.
   - `names` changes for exactly the proposed functions.
3. **Measured.** `codebreaker measure` on a module before and after accepting its proposals gives the same verdicts, function for
   function.

## Results

Measured on 2026-11-14, 2026-11-18 and 2026-11-26. They were not measured again for this page.

**What the first rules name** (2026-11-14, `names MODULE --propose`; all `import-wrapper`). Of the functions a module had no name for,
`lz32.dll` got 5 proposals (10 unnamed), `user32.dll` 40 (71), `gdi32.dll` 37 (493), `ole32.dll` 88 (2,046), `winmm.dll` 24 (140)
and `version.dll` 19 (24). The 16-bit modules and `kernel32.dll` got none.

The rules name the thin wrappers around an import and leave the rest to an assistant, which reads `--packets` and answers with
`--suggest` for a person to accept. A 16-bit module's functions are not wrappers (each starts with the Windows prolog and keeps its
data segment), so the import rule names none there.

**The judge's verdicts are the same** (2026-11-14): `measure` on `lz32.dll` with a fresh state folder, before and after accepting
5 proposals, gave 39 functions judged and 17 equivalent, 3 divergent and 19 no-compile both times, and the 447 per-function rows of
the program database were byte-identical.

**Scored against the module's own names** (2026-11-18, `names MODULE --measure`, which hides a module's own names from the rules and
compares). A proposal is *exact* when its name, without the rule's suffix, a leading underscore and a stdcall decoration, is the
truth (case ignored), and *related* when one contains the other.

| Module | Names it gives | Proposed | Related | Precision |
|---|---:|---:|---:|---|
| kernel32.dll | 506 | 13 | 10 | 77% |
| ole32.dll | 160 | 3 | 3 | 100% |
| user32.dll | 427 | 5 | 1 | 20% (`function-forward` 0 of 4) |
| gdi32.dll | 274 | 2 | 1 | 50% |
| comctl32, winmm, shell32, lz32 | 125, 180, 76, 12 | 0 | | |

The numbers are small because the ground truth is the exported API, and an exported function is rarely a wrapper.

**The callback rule and an assistant pass** (2026-11-26): on eight Windows 95 programs `--propose` gained 45 proposals (explorer 8,
shell32 19, comctl32 9, sndrec32 3, notepad 1), such as `RunDlgProc`, `NotepadWndProc` and `SoundRecorderDlgProc`.

For `notepad.exe` an assistant's reading of the 56 packets gave 49 names, the rules gave 7, and every one of Notepad's 56 functions
then had a name, a description and a source. `measure` before and after, on fresh state folders, gave 37 verified, 9 weak and 10
unverified both times, with the program database's rows identical but for their timestamps.

## Limits

- C++ output names data members `f_<offset>` and virtual functions `vf<slot>`; naming does not reach them yet.
- Parameter, local and struct-field names are not done. They need the decompiler to carry a name per variable through a
  verdict-neutral rename.
- Names are stored per body for the NE and PE lanes (Win16 and Win32, and Xbox 360 PE). DOS, the 8- and 16-bit consoles and the
  other platforms have no body digest yet.
- There is no ground truth with private names (a module with its debug symbols, or homebrew with published source) to measure the
  rules on internal functions.
- Accepted names are not yet carried back into a `Converted/` project with a before-and-after build and verdict check on a whole
  project.

The full record, as of 3.0.0: [NAMING.md](https://github.com/mrtitanic777/CodeBreaker/blob/v3.0.0/docs/NAMING.md).
