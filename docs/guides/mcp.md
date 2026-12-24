[Documentation](../README.md) / Guides

# CodeBreaker as an MCP server

`codebreaker mcp` gives an AI assistant CodeBreaker's tools over the Model Context Protocol: what a file is, its headers and instructions,
cross-references, reconstructed C and its verdict, and two builds side by side. It has 34 tools, one resource and one prompt, and works with
any MCP client (Claude Code, Claude Desktop, VS Code, Cursor). Source: `shells/CodeBreaker.App/src/ui/mcp_*.cpp`; tests:
`shells/CodeBreaker.App/tests/ui/mcp_server_test.cpp` and `mcp_services_test.cpp`.

The server itself sends nothing out and needs no account or key, but a command started with `run_command` may use the network (the Java
Minecraft tools download).

**Jump to:** [Connecting](#connecting) · [Several at once](#several-at-once) · [Addresses](#addresses-and-modules) · [Tools](#the-tools) ·
[Limits](#limits)

## Connecting

Run this once, from the unzipped folder (or the build's folder):

```powershell
.\bin\codebreaker.exe mcp --setup
```

It prints, with this copy's path filled in, the `claude mcp add --scope user codebreaker -- <path> mcp` line for Claude Code, the
`claude_desktop_config.json` entry for Claude Desktop (Settings, Developer, Edit Config), and the command and argument (`mcp`) for other
clients. Then ask, for example, "Use codebreaker to triage C:\Windows\notepad.exe". A **module** is a file path, or a name in the program
collection when Settings names one.

In this repository `.mcp.json` registers the server for Claude Code: it runs `CB_EXE`, or else `build/msvc/Migrated/bin/Release/codebreaker.exe`.
Approve it once. A session keeps the server it started with: after rebuilding, start a new session or reconnect.

### Over HTTP

```powershell
codebreaker mcp --http 8765
```

Streamable HTTP at `http://127.0.0.1:8765/mcp`. Every request needs `Authorization: Bearer <token>`: `CB_MCP_TOKEN`, or one made once and
kept in `<state>/mcp/http_token.txt` (delete the file for a new one). `--host H` listens elsewhere; `--allow-host NAME` (repeatable) answers
to another Host name, such as a tunnel's.

### On the internet (claude.ai)

> [!WARNING]
> This puts a server that reads files on your computer behind a public address. Nothing is set up for it by default.

Add `--public`: only the reading tools are offered (no `run_command`, `stop_job`, `name_function`, `propose_name`), and the token is also
accepted as the URL's first segment (`/<token>/mcp`) for clients that cannot send a header. It still needs a public HTTPS address, which a
tunnel gives:

```powershell
codebreaker mcp --http 8765 --public --allow-host <name>.trycloudflare.com
cloudflared tunnel --url http://127.0.0.1:8765
```

In claude.ai: Settings, Connectors, Add custom connector, URL `https://<name>/mcp`, "No sign-in", request header
`Authorization: Bearer <token>`. A free quick tunnel changes name when it reconnects; a named Cloudflare tunnel run as a service lasts.

## Several at once

By default each server starts the CodeBreaker service (`codebreaker serve`, on 127.0.0.1) on demand. It answers for every MCP server and
`codebreaker facts`, so they share the store, open databases, slow answers and jobs (`jobs` lists every interface's, with owners). With
`CB_SERVICE=0`, or if the service cannot start, a server answers for itself. Names and verdicts are in one SQLite database (WAL), so a name
given in one session is seen by all.

## Addresses and modules

A tool's `addr` is any of: hex with or without `0x` (`bfea1198`); for a PE, an RVA (the image base is added to a number below it); for a
16-bit module, `seg:off`; a name (export, analysis or symbol name, or one given with `name_function` to any module holding the same body);
for `xrefs`, an import: `KERNEL32!CommonUnimpStub`, `CommonUnimpStub` or `KERNEL32!#17`. Addresses come back as hex text, file offsets and
sizes as numbers. An import by ordinal carries its name when known, and where it came from.

## The tools

Thirty read; `run_command` and `stop_job` start and stop work; `name_function` and `propose_name` write to the store.

**Start here**

- `triage(module)`: what it is, imports and exports, what made it, the store's counts, each unverified function with its detail, where its
  authored source is, what to look at next
- `describe(path)`: what a file is, its platform and the lane that reconstructs it
- `modules(kind?, find?, only_in_store?, offset?, limit?, refresh?)`: the corpus with each module's numbers
- `coverage(refresh?)`: corpus totals per kind of module
- `progress()`: what a running sweep is doing: rate, recent modules, workers, rough ETA

The ledger behind `coverage`, `modules` and `progress` takes minutes when cold. It is worked out in the background and kept in
`<state>/mcp/ledger.json`; a later server answers from that copy, saying how old it is, while a fresh one is made.

**The file**

- `inspect(module, section?)`: headers, sections, imports, exports, resources, version, relocations
- `strings(module, find?, min_len?, offset?, limit?)`: ASCII and UTF-16 text with file offsets
- `hex_dump(module, offset?, length?, addr?)`: bytes from a file offset or where an address or name is stored (up to 16 KB)
- `resource(module, offset, size, type_id?, wide?)`: one resource; icons, bitmaps and cursors as images, the rest as text

**The code**

- `disasm(module, addr, count?)`: at a function's start the whole function; elsewhere (or with `count`) that many instructions. Lines carry
  address, file offset, bytes and a note naming what is referred to
- `xrefs(module, addr)`: call, jump, read, write, take and data references; a function's calls; for an import, its callers (direct or through
  a `jmp [slot]` thunk)
- `names(module, find?, offset?, limit?)`: every function and import with its best name and source; an unnamed one shows any proposal
- `proposals(module, state?)`: proposed names with description, rule or assistant, confidence and evidence ([Naming](naming.md))
- `identify(module)`: library and tool-made functions by signature, and what built the module
- `demangle(decorated)`: Microsoft C++ and stdcall names as declarations

**The reconstruction**

- `functions(module, cls?, find?, offset?, limit?)`: each function's class (verified, weak, unverified, not-judged, no-compile, no-source),
  name and why; counts and commonest reasons. Library and tool-made functions are counted as `identified`
- `function(module, addr)`: reconstructed source, verdict and detail (also the resource `codebreaker://function/{module}/{addr}`)
- `decompile_function(module, addr, wait?)`: one function decompiled now, not built or judged
- `source_tree(module, find?)`: where its source sits in the product's tree
- `projects(find?)`, `project(name, find?)`: the project folders under `Converted/`
- `reach_results(run?, platform?, judged_only?, find?, offset?, limit?)`: saved `reach` runs
- `read_file(path, offset?, length?)`: a text file from a project folder, the source tree, the state folder or this checkout. It refuses keys,
  `settings.json`, the HTTP token and `.git`

**Two builds**

- `compare_versions(module_a, module_b, status?, offset?, limit?, wait?)`: identical, changed (with a likeness score), added, removed, and
  names only the old build has; changed first
- `diff_function(module_a, module_b, addr, wait?)`: one function lined up: space the same, `~` other registers or constants, `-` only in the
  first, `+` only in the second

**Jobs and writing**

- `commands()`, `command_help(command)`: every command, and one in full
- `run_command(command, args?)`: a command as a background job (decompile, measure, `reach --judge`, ...), below normal priority. At most
  two jobs at a time and one `measure`
- `jobs()`, `job(job_id, offset?, tail?)`, `job_file(job_id, offset?, length?)`: jobs, state and output, and the file one wrote
- `stop_job(job_id)`: stops a job this server started
- `name_function(module, addr, name)`: names a function's body, so every module with the same code gets it
- `propose_name(module, addr, name, description?, confidence?)`: a proposal only; a person accepts it (`names MODULE --accept ADDR`).
  `run_command names MODULE --packets --c` gives an assistant the evidence

`decompile_function`, `compare_versions`, `diff_function` and the ledger are worked out in the background. If one takes longer than `wait`
seconds the tool says so; call again to pick it up (kept an hour).

The prompt `triage` asks the assistant to take a binary apart: the `triage` tool, a `measure` job if nothing is stored, then `disasm` and
`xrefs` on the functions worth a look.

## Limits

- Each answer is capped at 60,000 characters; long ones page with `offset` and `limit`.
- `read_file` reads only in the folders listed above.
- A verdict's detail does not give the address of a wild call.
- The function finder misses thunks reached only by a jump; `disasm` and `xrefs` still label them.
- Claude Code could not fetch MCP prompts or list resource templates when last tried (not dated, not checked again); use the `triage` tool.
