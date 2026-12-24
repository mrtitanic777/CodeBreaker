[Documentation](../README.md) / Guides

# CodeBreaker as an MCP server

`codebreaker mcp` lets an AI assistant take binaries apart with CodeBreaker's own tools. MCP is the Model Context Protocol, the
standard way an assistant talks to tools. The server shows what a file is, its headers, its code instruction by instruction,
what refers to what, the reconstructed C and its verdict, and two builds side by side.

It has 34 tools, one resource and one prompt. It works with any MCP client, such as Claude Code, Claude Desktop, VS Code or Cursor.
Its source is `shells/CodeBreaker.App/src/ui/mcp_*.cpp`, and its tests are `shells/CodeBreaker.App/tests/ui/mcp_server_test.cpp` and `mcp_services_test.cpp`.

## At a glance

| Question | Answer |
|---|---|
| How do I connect? | Run `.\bin\codebreaker.exe mcp --setup` once; it prints what to paste for your client |
| What does it offer? | 34 tools, one resource and one prompt: reading a binary, its reconstruction, and two builds side by side |
| Is anything sent out? | The server sends nothing out and needs no account or key. A command you start with `run_command` may use the network (`java decompile` does) |
| Can it go on the internet? | Yes, with `--public` and a tunnel (reading tools only); that is your decision |
| Biggest limit | Every answer is capped at 60,000 characters; long ones page with `offset` and `limit` |

**Jump to:** [Connecting](#connecting) · [Several at once](#several-at-once) · [Addresses and modules](#addresses-and-modules) ·
[The tools](#the-tools) · [A worked example](#a-worked-example-lz32dll) · [Limits](#limits)

## Connecting

### From a download or a build

The server runs on your computer and needs no account or key. Run this once, from the unzipped folder (or `build\` for a build
from source):

```powershell
.\bin\codebreaker.exe mcp --setup
```

It prints what to paste, with this copy's own path filled in:

- the `claude mcp add --scope user codebreaker -- <path> mcp` line for Claude Code, which then works from any folder;
- the `claude_desktop_config.json` entry for Claude Desktop (Settings, Developer, Edit Config);
- the command (`<path>`) and argument (`mcp`) any other MCP client takes.

Then ask the assistant, for example: "Use codebreaker to triage C:\Windows\notepad.exe". A **module** is a file path, or a name in
the program collection when Settings names one.

In this repository `.mcp.json` registers the server for Claude Code in the checkout: it runs the program that `CB_EXE` names, or
else the `build/msvc/Migrated/bin/Release/codebreaker.exe` path written in the file (edit it for your checkout). Approve the `codebreaker` server once.
A session keeps the server it started with: after the server is rebuilt, start a new session or reconnect it.

Claude Code's Connectors settings are not needed for this. They are for servers on the internet.

### Over HTTP

```powershell
codebreaker mcp --http 8765
```

This serves the same tools as streamable HTTP at `http://127.0.0.1:8765/mcp`. Every request must carry
`Authorization: Bearer <token>`. The token is `CB_MCP_TOKEN`, or one made once and kept in `<state>/mcp/http_token.txt` (delete the
file for a new one). `--host H` listens on another address. `--allow-host NAME` makes the server answer to another Host name, such
as a tunnel's (repeatable).

### On the internet (claude.ai)

> [!WARNING]
> This puts a server that reads files on your computer behind a public address. Whether to do that is your decision.
> Nothing is set up for it by default.

Add `--public`. The server then offers the reading tools only: no `run_command`, `stop_job`, `name_function` or `propose_name`, so
nothing from outside can start a process or change the store. It also takes the token as the URL's first segment, `/<token>/mcp`,
for clients that cannot send a header. It still needs a public HTTPS address in front of it, which a tunnel gives, and the
tunnel's name passed with `--allow-host`:

```powershell
codebreaker mcp --http 8765 --public --allow-host <name>.trycloudflare.com
cloudflared tunnel --url http://127.0.0.1:8765
```

In claude.ai: Settings, Connectors, Add custom connector. Give the URL `https://<name>/mcp`, choose "No sign-in", and add the request
header `Authorization: Bearer <token>`. A free quick tunnel (localhost.run, trycloudflare) changes its name when it reconnects, and
the connector then stops working. For one that lasts, run a named Cloudflare tunnel as a service.

## Several at once

By default each MCP server starts, on demand, the CodeBreaker service (`codebreaker serve`): one background program on 127.0.0.1
that answers for every MCP server and for `codebreaker facts`. They therefore share the function store, open databases, slow
answers and jobs, and `jobs` lists the jobs of every interface with each one's owner.

With `CB_SERVICE=0` a server answers for itself, and so does one whose service cannot be started or is gone. Names and verdicts live in one SQLite database in WAL mode, so
a name given in one session is seen by all.

## Addresses and modules

Wherever a tool takes `addr` it takes any of:

- an address in hex, with or without `0x` (`bfea1198`, `0x142a`);
- for a PE, an RVA (the image base is added when the number is below it);
- for a 16-bit module, `seg:off`;
- a name: an export, a name the analyses or debug symbols gave, or one given with `name_function` in any module holding the same
  body;
- for `xrefs`, an import: `KERNEL32!CommonUnimpStub`, `CommonUnimpStub` or `KERNEL32!#17`.

Addresses come back as hex text; file offsets and sizes as numbers. An import by ordinal carries its name when it is known
(`KERNEL32!CommonUnimpStub (#17)`) and says where the name came from. A module is a corpus name (`lz32.dll`) or a path.

## The tools

Thirty are reading tools. `run_command` and `stop_job` start and stop work, and `name_function` and `propose_name` write to the
store; `--public` hides those four.

**Start here**

- `triage(module)`: A module at a glance: what it is, exports and imports, what made it, the store's counts, each unverified function with its verdict's detail, where its authored source lives, and what to look at next
- `describe(path)`: What a file is, its platform, and the lane that reconstructs it
- `modules(kind?, find?, only_in_store?, offset?, limit?, refresh?)`: The corpus, with each module's ledger numbers
- `coverage(refresh?)`: How the corpus stands: totals and one row per kind of module
- `progress()`: What a running sweep is doing: rate, recent modules, workers, a rough ETA

The coverage ledger behind `coverage`, `modules` and `progress` takes minutes when cold. It is worked out in the background and kept
in `<state>/mcp/ledger.json`; a server started later answers from that copy, says how old it is, and works out a fresh one.

**The file itself**

- `inspect(module, section?)`: Headers, sections, imports, exports, resources, version, relocations: one `section` or all of it
- `strings(module, find?, min_len?, offset?, limit?)`: ASCII and UTF-16 text with file offsets
- `hex_dump(module, offset?, length?, addr?)`: Bytes from a file offset, or from where an address or function name is stored (up to 16 KB)
- `resource(module, offset, size, type_id?, wide?)`: One resource: icons, bitmaps and cursors as images, the rest as text

**The code**

- `disasm(module, addr, count?)`: At a function's start, the whole function as the analyses decode it; anywhere else (or with `count`), that many instructions straight on. Each line has the address, file offset, bytes, instruction, and a note naming what it refers to: a function, an import (through its thunk), a string
- `xrefs(module, addr)`: What refers to an address: call and jump sites, code that reads, writes or takes it, data that holds it. For a function, every call it makes. For an import, the code that calls it, directly or through a `jmp [slot]` thunk
- `names(module, find?, offset?, limit?)`: Every function and import with its best name and where the name came from. An unnamed function that has a proposal carries it as `proposed`
- `proposals(module, state?)`: The names proposed for unnamed functions, each with a description, the rule or assistant that made it, its confidence and its evidence; see [Naming](naming.md)
- `identify(module)`: Functions a runtime library or a tool made, found by signature, and what built the module
- `demangle(decorated)`: Microsoft C++ and stdcall decorated names as declarations

**The reconstruction**

- `functions(module, cls?, find?, offset?, limit?)`: Every function in the store with its class (verified, weak, unverified, not-judged, no-compile, no-source), name and why; counts and the commonest reasons. Library and tool-made functions are counted under `identified`
- `function(module, addr)`: One function: its reconstructed source, verdict and the verdict's detail. Also the resource `codebreaker://function/{module}/{addr}`
- `decompile_function(module, addr, wait?)`: One function decompiled now, without a job. Not built or judged: `function` has what the store holds
- `source_tree(module, find?)`: Where the module's source sits in the product's source tree, each file marked source, notes or built
- `projects(find?)`, `project(name, find?)`: The project folders under Converted/ and what was done in each
- `reach_results(run?, platform?, judged_only?, find?, offset?, limit?)`: The saved `reach` runs and the programs they found and judged
- `read_file(path, offset?, length?)`: A text file from a project folder, the source tree, the state folder or this checkout

**Two builds**

- `compare_versions(module_a, module_b, status?, offset?, limit?, wait?)`: Two builds function by function: identical, changed (with a likeness score), added, removed, and names the old build gives that the new one leaves unnamed. Changed pairs first
- `diff_function(module_a, module_b, addr, wait?)`: One function in both builds, lined up by kind of instruction: ` ` the same, `~` the same instruction with other registers or constants, `-` only in the first, `+` only in the second

**Jobs and writing**

- `commands()`, `command_help(command)`: Every `codebreaker` command (the nine verbs and the older names they took over, which still work), and one in full
- `run_command(command, args?)`: Starts a command as a background job and returns its id: decompile, measure, reach --judge, pe-source, recompile-project, xna, java, ... At most two jobs at a time, and one `measure`
- `jobs()`, `job(job_id, offset?, tail?)`, `job_file(job_id, offset?, length?)`: The jobs, a job's state and output, and the file it wrote
- `stop_job(job_id)`: Stops a job this server started (that process only)
- `name_function(module, addr, name)`: Names a function's body in the store, so every module holding the same code gets the name
- `propose_name(module, addr, name, description?, confidence?)`: Stores a proposed name for an unnamed function, apart from the names: it becomes a name only when a person accepts it (`names MODULE --accept ADDR`). `run_command names MODULE --packets --c` gives an assistant the evidence

Slow answers (`decompile_function`, `compare_versions`, `diff_function`, the ledger) are worked out in the background. When one takes
longer than `wait` seconds the tool says so, and calling again picks it up. They are kept for an hour.

**The prompt.** `triage` (a prompt, beside the tool of the same name) asks the assistant to take a binary apart: the `triage` tool
first, a `measure` job if nothing is stored, then `disasm` and `xrefs` on each function to look at, and what most likely went wrong.

## A worked example: lz32.dll

The first real use, a triage of Windows 95's `lz32.dll`, is what most of the reading tools came from. The counts below are those of
that first run (2026-11-14) and were not measured again for this page.

1. `triage lz32.dll`: a 32-to-16-bit flat thunk (19 functions made by the thunk compiler); 17 of 20 judged functions verified.
   Three were not: `DllMain` (`exit ret vs wild-call`), `GetExpandedNameW` and `LZOpenFileW` (stack cleanup 4 against 12 and 16 bytes).
2. `disasm lz32.dll GetExpandedNameW`: `xor eax,eax; mov cl,2; jmp` to a thunk for `KERNEL32!CommonUnimpStub (#17)`, which returns EAX
   and pops CL arguments. The decompiled C calls it without those registers, so the cleanup differs. The cause is in the register
   arguments, not the prototype.
3. `xrefs lz32.dll CommonUnimpStub`: both W functions, through the thunk at 0x142A.
4. `disasm lz32.dll sub_001057`: pops its own return address into EDX, pushes three more arguments and tail-jumps to `ThunkInitLSF`,
   the likely wild call in `DllMain`.
5. `diff_function lz32.dll <win98 lz32.dll> LZClose`: the same code with registers swapped.

## Limits

- Every answer is capped at 60,000 characters. Long ones page with `offset` and `limit`.
- `read_file` reads only inside Converted/, the state folder, this checkout and the source tree.
- The verdict detail does not give the address of a wild call (that is on the emulator side).
- The function finder misses thunks reached only by a jump; `disasm` and `xrefs` label them anyway.
- Claude Code could not fetch MCP prompts or list resource templates when this was last checked (not dated), so there the `triage` tool is the
  way in.
