// no_toolchains.cjs -- builds small programs with CodeBreaker alone: no Open Watcom, no Visual Studio, no SDK can be found by the run.
//
//     node no_toolchains.cjs codebreaker.exe FOLDER [--target i386|i86] [--keep]
//
// Every NAME.c and NAME.cpp in FOLDER is compiled and linked. Beside it may lie
//     NAME.expected    what the program writes and `exit N` as its last line: it is run, and must do the same
//     NAME.options     words for the compiler, one a line
//     NAME.compile     words for `codebreaker compile`: that makes the object, and `codebreaker link` the program with the words of NAME.options
// A program without NAME.expected is only built. The ones for i86 are only built too: Windows has no DOS any more.
// The toolchains on this computer stay where they are. The run is told of an empty folder for each of them.
'use strict';
const fs = require('fs'), os = require('os'), path = require('path'), { spawnSync } = require('child_process');

const words = process.argv.slice(2);
const option = (name, value) => { const at = words.indexOf(name); return at < 0 ? value : words.splice(at, value === undefined ? 1 : 2).at(-1); };
const keep = option('--keep') !== undefined;
const target = option('--target', 'i386');
const [program, folder] = words.map(w => path.resolve(w));
if (!program || !folder || !['i386', 'i86'].includes(target)) {
    console.error('node no_toolchains.cjs codebreaker.exe FOLDER [--target i386|i86] [--keep]');
    process.exit(2);
}

const place = fs.mkdtempSync(path.join(os.tmpdir(), 'cb-alone-'));
const nothing = path.join(place, 'nothing');
fs.mkdirSync(nothing);

// Only what Windows itself needs, and an empty folder for each toolchain CodeBreaker looks for.
const environment = { CB_NO_HOST_SCAN: '1', CB_SERVICE: 'off', PATH: path.join(process.env.SystemRoot, 'System32') };
for (const name of ['SystemRoot', 'SystemDrive', 'TEMP', 'TMP', 'USERPROFILE', 'LOCALAPPDATA', 'APPDATA', 'CB_CHECKOUT_ROOT', 'CB_STATE', 'CB_NEW_LINKER', 'CB_WLINK'])
    if (process.env[name]) environment[name] = process.env[name];
for (const tool of ['OPENWATCOM', 'MSVC152', 'PERIOD_COMPILER', 'MSC6', 'XENIX_C', 'MASM', 'VISUAL_STUDIO', 'HOST_CXX', 'MSBUILD', 'REFERENCE', 'XBOX360_SDK'])
    environment['CB_' + tool] = nothing;

const start = (file, given, where) => spawnSync(file, given, { cwd: where, env: environment, encoding: 'latin1', windowsHide: true, timeout: 120000 });
const plain = text => text.replace(/\r\n/g, '\n');

let good = 0, bad = 0;
for (const file of fs.readdirSync(folder).filter(f => /\.(c|cpp)$/i.test(f)).sort()) {
    const name = file.replace(/\.\w+$/, ''), beside = kind => path.join(folder, name + kind);
    const where = path.join(place, name);
    fs.mkdirSync(where);
    fs.copyFileSync(path.join(folder, file), path.join(where, file));
    const listed = kind => fs.existsSync(beside(kind)) ? plain(fs.readFileSync(beside(kind), 'latin1')).split('\n').filter(Boolean) : [];
    const more = listed('.options');
    const from = Date.now();
    let made;
    if (fs.existsSync(beside('.compile'))) {
        made = start(program, ['compile', '--target', target, ...listed('.compile'), '-zq', `-fo=${name}.obj`, file], where);
        if (made.status === 0) made = start(program, ['link', '--target', target, '/nologo', ...(target === 'i86' ? [name + '.obj;'] : [...more, name + '.obj'])], where);
    } else made = start(program, ['cl', '--target', target, '/nologo', file, ...more], where);
    const time = Date.now() - from;
    const exe = path.join(where, name + '.exe');
    let fault = '';
    if (made.status !== 0 || !fs.existsSync(exe)) fault = `not built (exit ${made.status})\n${made.stdout ?? ''}${made.stderr ?? ''}${made.error ?? ''}`;
    let done = 'built';
    if (!fault && target === 'i386' && fs.existsSync(beside('.expected'))) {
        const ran = start(exe, [], where);
        const got = `${plain(ran.stdout ?? '')}exit ${ran.status}\n`, wanted = plain(fs.readFileSync(beside('.expected'), 'latin1'));
        if (got !== wanted) fault = `does something else\n--- expected\n${wanted}--- done\n${got}`;
        done = 'built and run';
    }
    console.log(`${fault ? 'FAIL' : 'ok  '}  ${file}  ${fault || done}  ${time} ms`);
    fault ? ++bad : ++good;
}
if (keep) console.log(place);
else fs.rmSync(place, { recursive: true, force: true });
console.log(`${good} good, ${bad} not`);
process.exit(bad || !good ? 1 : 0);
