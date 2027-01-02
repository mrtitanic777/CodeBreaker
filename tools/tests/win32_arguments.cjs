// Makes config/symbols/win32_arguments.json: how many bytes of arguments a function of Windows takes off the stack when it returns (32 bits, x86).
//
//     node tools/tests/win32_arguments.cjs FOLDER...            says how the table in the repository differs from what the sources say
//     node tools/tests/win32_arguments.cjs --write FOLDER...    writes it
//
// Two sources, both Microsoft's, and nothing of either is kept but names and numbers:
//   * import libraries: every .lib for x86 below the folders (SDKs, DDKs, compilers). `_CreateFileA@28` says the number itself. Only names that a
//     header (.h) below the folders has too, and those of the NT kernel's libraries, for which not every kit has the headers: what else no header tells
//     of is private, changes from one Windows to the next, and has names that other programs' DLLs have as well.
//   * a name without a number (`_NdrClientCall2`) whose header says __cdecl takes off nothing: 0.
//   * config/knowledge/windows/declarations/windows32.txt, made from the SDK's headers: the arguments' types, counted; 0 for a __cdecl function, whose
//     caller takes them off.
// A library is believed before a header. Where two libraries have different numbers for a name, the one that the header says is taken; without a
// header the name is left out: a wrong number spoils every caller, a missing one is found out from the module that exports the function.
// The table does not say which DLL it means, so names that other DLLs are likely to have as well stay out: the C library's, in whatever library they
// stand (the kernel's have some too; its functions take off nothing, and a 0 here would say that they have no arguments), those of winsqlite3.dll (stdcall there, cdecl in every sqlite3.dll that a program brings along), and a library's names of one plain
// word ("Free", "help") where neither our list of Windows' functions nor a library of the system's own DLLs has them. SVRAPI.DLL of Windows 95 has functions by the names of NETAPI32.DLL's and with other arguments: these are
// netapi32's. OLECLI32.DLL and OLESVR32.DLL, OLE's first edition, have OleCreate, OleDraw and others with other arguments than OLE32.DLL: these are ole32's.
'use strict';
require('os').setPriority(19);
const fs = require('fs');
const path = require('path');

const given = process.argv.slice(2);
const writes = given[0] === '--write';
const folders = writes ? given.slice(1) : given;
if (!folders.length) {
    console.error('usage: node win32_arguments.cjs [--write] FOLDER...');
    process.exit(2);
}
const config = path.join(__dirname, '..', '..', 'config');
const target = path.join(config, 'symbols', 'win32_arguments.json');

// ---- the libraries: name -> number -> files ------------------------------------------------------------------------------------------------------

const libraries = new Map();
const X86 = 0x14c;
const text = (bytes, at) => bytes.toString('latin1', at, bytes.indexOf(0, at));
const plain = new Map();   // names without a number -> a file
const kernels = new Set(); // names of the NT kernel's libraries
const isOfKernel = (file) => /^(ntoskrnl|ntkrnlpa|hal|ndis|tdi|scsiport|videoprt|ks|portcls|classpnp|wdm|ntdll)\.lib$/i.test(path.basename(file));
function symbol(decorated, file) {
    const found = /^_([A-Za-z_]\w*)(?:@(\d+))?$/.exec(decorated);
    if (!found) return;
    if (isOfC(file)) return void namesOfC.add(found[1]);
    if (isOfKernel(file)) kernels.add(found[1]);
    if (found[2] === undefined) return void plain.set(found[1], file);
    const numbers = libraries.get(found[1]) ?? libraries.set(found[1], new Map()).get(found[1]);
    const files = numbers.get(Number(found[2])) ?? numbers.set(Number(found[2]), new Set()).get(Number(found[2]));
    files.add(file);
}
function member(bytes, file) {
    if (bytes.length < 20) return;
    if (bytes.readUInt32LE(0) === 0xffff0000) {   // the short form of an import
        if (bytes.readUInt16LE(6) === X86) symbol(text(bytes, 20), file);
        return;
    }
    const symbols = bytes.readUInt32LE(8);
    const count = bytes.readUInt32LE(12);
    if (bytes.readUInt16LE(0) !== X86 || !symbols || symbols + 18 * count > bytes.length) return;
    for (let i = 0; i < count; ++i) {             // (the long form: an object that defines __imp__Name@4)
        const at = symbols + 18 * i;
        const name = bytes.readUInt32LE(at) ? bytes.toString('latin1', at, at + 8).replace(/\0.*$/s, '') : text(bytes, symbols + 18 * count + bytes.readUInt32LE(at + 4));
        if (name.startsWith('__imp_') && bytes.readInt16LE(at + 12) > 0) symbol(name.slice(6), file);
        i += bytes[at + 17];
    }
}
function archive(bytes, file) {
    for (let at = 8; at + 60 <= bytes.length;) {
        const size = Number.parseInt(bytes.toString('latin1', at + 48, at + 58), 10);
        if (!(size >= 0)) break;
        if (bytes[at] !== 0x2f || /\d/.test(String.fromCharCode(bytes[at + 1]))) member(bytes.subarray(at + 60, at + 60 + size), file);
        at += 60 + size + (size & 1);
    }
}
const isPassedOver = (file) => /^(svrapi|olecli32|olesvr32|winsqlite3|xapobase.*)\.lib$/i.test(path.basename(file));
const isOfC = (file) => /^(ucrt.*|msvc.*|crtdll|vcruntime.*|libc.*)\.lib$/i.test(path.basename(file));
const namesOfC = new Set();
const isOfSystem = (file) => /^(kernel32|user32|gdi32|advapi32|ntdll|ntoskrnl|hal|wsock32|ws2_32)\.lib$/i.test(path.basename(file));
const isOfWindows95 = (file) => /^svrapi\.dll$/i.test(path.basename(file));
const words = new Set();      // of all headers
const cdecls = new Set();     // the functions that they declare __cdecl
let files = 0;
let headerFiles = 0;
function walk(folder) {
    for (const entry of fs.readdirSync(folder, { withFileTypes: true })) {
        const file = path.join(folder, entry.name);
        if (entry.isDirectory()) {
            if (!/^(alpha|mips|ppc|amd64|x64|arm\w*|ia64)$/i.test(entry.name)) walk(file);
        } else if (/\.h$/i.test(entry.name)) {
            ++headerFiles;
            const header = fs.readFileSync(file, 'latin1');
            for (const [word] of header.matchAll(/[A-Za-z_]\w*/g)) words.add(word);
            for (const [, name] of header.matchAll(/\b(?:__cdecl|_cdecl|CDECL|WINAPIV|STDAPIVCALLTYPE|RPC_VAR_ENTRY|VFWAPIV)\s+(\w+)\s*\(/g)) cdecls.add(name);
        } else if (/\.lib$/i.test(entry.name) && !isPassedOver(entry.name)) {
            const bytes = fs.readFileSync(file);
            if (bytes.toString('latin1', 0, 8) !== '!<arch>\n') continue;
            ++files;
            archive(bytes, file);
        }
    }
}
folders.forEach(walk);
const untold = [...libraries.keys()].filter((name) => !words.has(name) && !kernels.has(name));
for (const name of untold) libraries.delete(name);
for (const [name, file] of plain) {
    if (cdecls.has(name) && !namesOfC.has(name) && !libraries.has(name)) libraries.set(name, new Map([[0, new Set([file])]]));
}

// ---- the headers: name -> numbers ------------------------------------------------------------------------------------------------------------------

const rows = fs.readFileSync(path.join(config, 'knowledge', 'windows', 'declarations', 'windows32.txt'), 'latin1').split(/\r?\n/).filter(Boolean).map((line) => line.split('\t'));
const wide = new Map(rows.filter((row) => row[0] === 'W').map((row) => [row[1], Number(row[2])]));
const pointers = new Set(rows.filter((row) => row[0] === 'P').map((row) => row[1]));
const sizes = new Map(rows.filter((row) => row[0] === 'S' && row[2] !== '-').map((row) => [row[1], Number(row[2])]));
const eight = /^(double|DOUBLE|DATE|LONGLONG|ULONGLONG|DWORDLONG|__int64|CY|LARGE_INTEGER|ULARGE_INTEGER)$/;
function argumentBytes(type) {   // (as symbols/windows_libraries counts them)
    if (type === '...') return 0;
    if (type.includes('*')) return 4;
    const word = type.split(' ').filter((w) => w && !/^(const|CONST|struct|IN|OUT)$/.test(w)).pop() ?? '';
    if (eight.test(word)) return 8;
    if (wide.has(word)) return wide.get(word);
    return pointers.has(word) || !sizes.has(word) ? 4 : Math.ceil(sizes.get(word) / 4) * 4;
}
const headers = new Map();
for (const row of rows.filter((r) => r[0] === 'F' && !isOfWindows95(r[6] ?? ''))) {
    let bytes = 0;
    if (row[3] !== 'cdecl') for (let i = 8; i < row.length; i += 2) bytes += argumentBytes(row[i]);
    (headers.get(row[1]) ?? headers.set(row[1], new Set()).get(row[1])).add(bytes);
}

for (const [name, said] of libraries) {
    const isOneWord = /^[A-Za-z]?[a-z]+$/.test(name);
    if (isOneWord && !headers.has(name) && ![...said.values()].some((files) => [...files].some(isOfSystem))) libraries.delete(name);
}

// ---- both ------------------------------------------------------------------------------------------------------------------------------------------

const old = new Map(Object.entries(JSON.parse(fs.readFileSync(target, 'utf8'))));
const made = new Map();
const doubtful = [];
const apart = [];      // a header that says another number than every library
const before = (name) => (old.has(name) ? `; ${old.get(name)} in the table` : '');
const list = (numbers) => [...numbers].sort((a, b) => a - b).join(' or ');
for (const name of new Set([...libraries.keys(), ...headers.keys()])) {
    const said = libraries.get(name);
    const header = headers.get(name) ?? new Set();
    const numbers = said ? [...said.keys()] : [...header];
    if (said && header.size && !numbers.some((n) => header.has(n))) apart.push(`${name}: the header ${list(header)}, ${path.basename([...said.values()][0].values().next().value)} ${list(numbers)}`);
    const agreed = said ? numbers.filter((n) => header.has(n)) : numbers;
    const one = numbers.length === 1 ? numbers[0] : agreed.length === 1 ? agreed[0] : undefined;
    if (one === undefined) doubtful.push(`${name}: ${said ? numbers.map((n) => `${n} (${[...new Set([...said.get(n)].map((f) => path.basename(f).toLowerCase()))].slice(0, 3).join(', ')})`).join(', ') : list(numbers)}${before(name)}`);
    else made.set(name, one);
}

const changed = [...old].filter(([name, n]) => made.has(name) && made.get(name) !== n);
const gone = [...old].filter(([name]) => !made.has(name));
const added = [...made].filter(([name]) => !old.has(name));
const say = (title, lines) => console.log([`\n${title}: ${lines.length}`, ...lines.sort().map((line) => `  ${line}`)].join('\n'));
console.log(`libraries read: ${files}, headers: ${headerFiles}; names with a number in both: ${libraries.size} (${untold.length} more in no header); functions in the headers' list: ${headers.size}; in the table: ${made.size}`);
say('another number', changed.map(([name, n]) => `${name}: ${n} in the table, ${made.get(name)} by ${libraries.has(name) ? 'library' : 'header'}`));
say('in the table and in no source', gone.map(([name, n]) => `${name}: ${n}`));
say('two numbers, left out', doubtful);
say('header and library differ, the library is taken', apart);
say('not in the table yet', added.map(([name, n]) => `${name}: ${n}`));
if (writes) {
    const names = [...made.keys()].sort();
    fs.writeFileSync(target, `{\n${names.map((name) => `"${name}": ${made.get(name)}`).join(',\n')}\n}\n`);
    console.log(`written: ${target}`);
} else if (changed.length || gone.length || added.length) {
    process.exitCode = 1;
}
