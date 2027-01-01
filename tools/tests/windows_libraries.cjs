// Compares the functions of config/knowledge/windows/declarations with the import libraries of SDKs and DDKs on this machine: the DLL, in 16 bits
// the module and its number, in 32 bits the bytes of the arguments (of functions that name no DLL as well: in any library). Nothing of those
// libraries is kept or written.
//
//     node tools/tests/windows_libraries.cjs FOLDER...        every .lib below the folders (32 bits: those for x86 only)
//
// It ends with 1 where a library has the function with other bytes or another number, where only another DLL's library has it, and where the
// list's mark "only by the DLL" is missing or is there without need. And where a function has two parameters of one name: both sides of an #ifdef.
// And where a list's last line (the checksum) does not fit the others: every command that reads the list would stop.
'use strict';
const fs = require('fs');
const path = require('path');

const folders = process.argv.slice(2);
if (!folders.length) {
    console.error('usage: node windows_libraries.cjs FOLDER...');
    process.exit(2);
}
const lists = path.join(__dirname, '..', '..', 'config', 'knowledge', 'windows', 'declarations');
const rows = (name) => fs.readFileSync(path.join(lists, name), 'latin1').split(/\r?\n/).filter(Boolean).map((line) => line.split('\t'));
const list32 = rows('windows32.txt');
const list16 = rows('windows16.txt');

// ---- the libraries ----------------------------------------------------------------------------------------------------------------------------

const imports32 = new Map();   // "dll|name" -> [{symbol, file}]
const imports16 = new Map();   // NAME -> [{module, number, file}]
const add = (map, key, value) => (map.get(key) ?? map.set(key, []).get(key)).push(value);
const plain = (symbol) => symbol.replace(/^[_@?]/, '').replace(/@\d+$/, '');
const text = (bytes, at) => bytes.toString('latin1', at, bytes.indexOf(0, at));

function member32(bytes, name, file) {
    if (bytes.length < 20) return;
    if (bytes.readUInt32LE(0) === 0xffff0000) {   // the short form
        if (bytes.readUInt16LE(6) !== 0x14c) return;
        const symbol = text(bytes, 20);
        add(imports32, `${text(bytes, 21 + symbol.length).toLowerCase()}|${plain(symbol)}`, { symbol, file });
        return;
    }
    const symbols = bytes.readUInt32LE(8);
    const count = bytes.readUInt32LE(12);
    if (bytes.readUInt16LE(0) !== 0x14c || !symbols || symbols + 18 * count > bytes.length || !/\.(dll|drv|exe|cpl|ocx|acm)$/i.test(name)) return;
    for (let i = 0; i < count; ++i) {
        const at = symbols + 18 * i;
        const symbol = bytes.readUInt32LE(at) ? bytes.toString('latin1', at, at + 8).replace(/\0.*$/s, '') : text(bytes, symbols + 18 * count + bytes.readUInt32LE(at + 4));
        i += bytes[at + 17];
        if (symbol.startsWith('__imp_')) add(imports32, `${name.toLowerCase()}|${plain(symbol.slice(6))}`, { symbol: symbol.slice(6), file });
    }
}

function archive(bytes, file) {
    let names = '';
    for (let at = 8; at + 60 <= bytes.length;) {
        const name = bytes.toString('latin1', at, at + 16).trim();
        const size = Number.parseInt(bytes.toString('latin1', at + 48, at + 58), 10);
        const data = at + 60;
        if (!(size >= 0)) break;
        if (name === '//') {
            names = bytes.toString('latin1', data, data + size);
        } else if (name !== '/') {
            const long = /^\/(\d+)$/.exec(name);
            member32(bytes.subarray(data, data + size), (long ? names.slice(Number(long[1])).split(/[\0\n]/)[0] : name).replace(/\/$/, ''), file);
        }
        at = data + size + (size & 1);
    }
}

function library16(bytes, file) {
    const page = bytes.readUInt16LE(1) + 3;
    for (let at = page; at + 3 < bytes.length;) {
        const kind = bytes[at];
        const size = bytes.readUInt16LE(at + 1);
        if (kind === 0xf1) break;
        if (kind === 0x88 && bytes[at + 4] === 0xa0 && bytes[at + 5] === 1) {
            let next = at + 7;
            const word = () => {
                const value = bytes.toString('latin1', next + 1, next + 1 + bytes[next]);
                next += 1 + bytes[next];
                return value;
            };
            const name = word();
            const module = word();
            add(imports16, name.toUpperCase(), { module: module.toUpperCase(), number: bytes[at + 6] ? bytes.readUInt16LE(next) : 0, file });
        }
        at += 3 + size;
        if (kind === 0x8a || kind === 0x8b) at = Math.ceil(at / page) * page;
    }
}

let files = 0;
function walk(folder) {
    for (const entry of fs.readdirSync(folder, { withFileTypes: true })) {
        const file = path.join(folder, entry.name);
        if (entry.isDirectory()) {
            if (!/^(alpha|mips|ppc|amd64|x64|arm\w*|ia64)$/i.test(entry.name)) walk(file);
        } else if (/\.lib$/i.test(entry.name)) {
            const bytes = fs.readFileSync(file);
            ++files;
            if (bytes.toString('latin1', 0, 8) === '!<arch>\n') archive(bytes, file);
            else if (bytes[0] === 0xf0) library16(bytes, file);
        }
    }
}
folders.forEach(walk);

// ---- the list ---------------------------------------------------------------------------------------------------------------------------------

const wide = new Map(list32.filter((row) => row[0] === 'W').map((row) => [row[1], Number(row[2])]));
const pointers = new Set(list32.filter((row) => row[0] === 'P').map((row) => row[1]));
const sizes = new Map(list32.filter((row) => row[0] === 'S' && row[2] !== '-').map((row) => [row[1], Number(row[2])]));
const eight = /^(double|DOUBLE|DATE|LONGLONG|ULONGLONG|DWORDLONG|__int64|CY|LARGE_INTEGER|ULARGE_INTEGER)$/;
function argumentBytes(type) {   // (as symbols/windows_libraries counts them)
    if (type === '...') return 0;
    if (type.includes('*')) return 4;
    const word = type.split(' ').filter((w) => w && !/^(const|CONST|struct|IN|OUT)$/.test(w)).pop() ?? '';
    if (eight.test(word)) return 8;
    if (wide.has(word)) return wide.get(word);
    return pointers.has(word) || !sizes.has(word) ? 4 : Math.ceil(sizes.get(word) / 4) * 4;
}

const byName = new Map();
for (const key of imports32.keys()) add(byName, key.slice(key.indexOf('|') + 1), key.slice(0, key.indexOf('|')));
const wrong = [];
const only = new Map();
const count = { functions32: 0, given32: 0, withoutDll: 0, functions16: 0, given16: 0 };
function mark(row, given) {
    const marked = row[7] === 'only by the DLL';
    if (row[0] === 'F' && marked === given) wrong.push(`${row[1]} (${row[6]}): ${given ? 'marked, but a library has it' : 'in no library, and not marked'}`);
    if (!given) only.set(row[6].split('.')[0], (only.get(row[6].split('.')[0]) ?? 0) + 1);
}
function symbolOf(row) {
    let bytes = 0;
    for (let i = 8; i < row.length; i += 2) bytes += argumentBytes(row[i]);
    return row[3] === 'cdecl' ? `_${row[1]}` : `_${row[1]}@${bytes}`;
}
for (const row of [...list32, ...list16].filter((r) => r[0] === 'F')) {
    const names = row.filter((cell, i) => i > 8 && i % 2 && cell && !cell.startsWith('_'));
    if (new Set(names).size !== names.length) wrong.push(`${row[1]} (${row[5]}): two parameters of one name`);
}
for (const row of list32.filter((r) => r[0] === 'F' && !r[6])) {
    const symbols = (byName.get(row[1]) ?? []).flatMap((dll) => imports32.get(`${dll}|${row[1]}`)).filter((one) => /^_\w+(@\d+)?$/.test(one.symbol));
    if (!symbols.length) continue;
    ++count.withoutDll;
    if (!symbols.some((one) => one.symbol === symbolOf(row))) wrong.push(`${row[1]} (${row[5]}): we say ${symbolOf(row)}, ${path.basename(symbols[0].file)} has ${symbols[0].symbol}`);
}
for (const row of list32.filter((r) => r[0] === 'F' && r[6])) {
    const found = imports32.get(`${row[6].toLowerCase()}|${row[1]}`);
    const symbol = symbolOf(row);
    ++count.functions32;
    if (found) ++count.given32;
    mark(row, Boolean(found));
    if (found && !found.some((one) => one.symbol === symbol || !/^_/.test(one.symbol))) wrong.push(`${row[6]}: we say ${symbol}, ${path.basename(found[0].file)} has ${found[0].symbol}`);
}
for (const row of list16.filter((r) => (r[0] === 'F' && r[6]) || r[0] === 'X')) {
    const [module, number] = row[row[0] === 'F' ? 6 : 2].split('.');
    const upper = row[1].toUpperCase();
    const found = [`_${upper}`, upper].flatMap((name) => imports16.get(name) ?? []).filter((one) => one.module === module.toUpperCase());
    const given = found.some((one) => one.number === Number(number));
    ++count.functions16;
    if (given) ++count.given16;
    if (row[0] === 'F') mark(row, given);
    else if (!given) wrong.push(`${row[1]} (${row[2]}): in no library`);
    if (!given && found.some((one) => one.number)) wrong.push(`${row[1]}: we say ${module}.${number}, ${path.basename(found[0].file)} has ${found[0].number}`);
}
const ends = require('child_process').spawnSync(process.execPath, [path.join(__dirname, 'windows_lists.cjs'), '--check'], { encoding: 'utf8' });
if (ends.status !== 0) wrong.push(...(ends.stdout.trim().split('\n').filter(Boolean)), 'node tools/tests/windows_lists.cjs makes the last lines anew');
console.log(`libraries read: ${files}`);
console.log(`32 bits: ${count.functions32} functions with a DLL, ${count.given32} of them in an import library; ${count.withoutDll} without a DLL that a library has`);
console.log(`16 bits: ${count.functions16} names with module and number, ${count.given16} of them in an import library`);
console.log(`only by the DLL: ${[...only].sort((a, b) => b[1] - a[1]).map(([dll, n]) => `${dll} ${n}`).join(', ')}`);
for (const line of wrong) console.log(`  ${line}`);
console.log(`faults: ${wrong.length}`);
process.exit(wrong.length ? 1 : 0);
