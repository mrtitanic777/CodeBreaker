// no_toolchains.cjs -- builds small programs with CodeBreaker alone: no Open Watcom, no Visual Studio, no SDK can be found by the run.
//
//     node no_toolchains.cjs codebreaker.exe FOLDER [--target i386|i86] [--run16 cb_run16.exe] [--keep]
//
// Every NAME.c and NAME.cpp in FOLDER is compiled and linked. Beside it may lie
//     NAME.expected    what the program writes and `exit N` as its last line: it is run, and must do the same
//     NAME.expected_i86  the same for the program of 16 bits, where that does something else
//     NAME.options     words for the compiler, one a line
//     NAME.words       the program's arguments, one a line
//     NAME.models      memory models, one a line: the program is for 16 bits, and is made and run once in each of them
//     NAME.compile     words for `codebreaker compile`: that makes the object, and `codebreaker link` the program with the words of NAME.options;
//                      for 16 bits it is made and run, too, without those words
// A program without NAME.expected is only built. Windows has no DOS any more, so 16-bit programs run in CodeBreaker's emulator, cb_run16:
// the one --run16 names, or the one beside codebreaker.exe, where the build puts it.
// --target takes only the programs for that one.
// The toolchains on this computer stay where they are. The run is told of an empty folder for each of them.
'use strict';
const fs = require('fs'), os = require('os'), path = require('path'), { spawnSync } = require('child_process');

const words = process.argv.slice(2);
const option = (name, value) => { const at = words.indexOf(name); return at < 0 ? value : words.splice(at, value === undefined ? 1 : 2).at(-1); };
const keep = option('--keep') !== undefined;
const target = option('--target', '');
const emulator = path.resolve(option('--run16', path.join(path.dirname(words[0] ?? ''), 'cb_run16.exe')));
const [program, folder] = words.map(w => path.resolve(w));
if (!program || !folder || !['', 'i386', 'i86'].includes(target)) {
    console.error('node no_toolchains.cjs codebreaker.exe FOLDER [--target i386|i86] [--run16 cb_run16.exe] [--keep]');
    process.exit(2);
}

const place = fs.mkdtempSync(path.join(os.tmpdir(), 'cb-alone-'));
const nothing = path.join(place, 'nothing');
fs.mkdirSync(nothing);

// Only what Windows itself needs, and an empty folder for each toolchain CodeBreaker looks for.
const environment = { CB_NO_HOST_SCAN: '1', CB_SERVICE: 'off', PATH: path.join(process.env.SystemRoot, 'System32') };
for (const name of ['SystemRoot', 'SystemDrive', 'TEMP', 'TMP', 'USERPROFILE', 'LOCALAPPDATA', 'APPDATA', 'CB_CHECKOUT_ROOT', 'CB_STATE', 'CB_WLINK'])
    if (process.env[name]) environment[name] = process.env[name];
for (const tool of ['OPENWATCOM', 'MSVC152', 'PERIOD_COMPILER', 'MSC6', 'XENIX_C', 'MASM', 'VISUAL_STUDIO', 'HOST_CXX', 'MSBUILD', 'REFERENCE', 'XBOX360_SDK'])
    environment['CB_' + tool] = nothing;

const start = (file, given, where) => spawnSync(file, given, { cwd: where, env: environment, encoding: 'latin1', windowsHide: true, timeout: 120000 });
const plain = text => text.replace(/\r\n/g, '\n');
const lines = file => fs.existsSync(file) ? plain(fs.readFileSync(file, 'latin1')).split('\n').filter(Boolean) : [];

let good = 0, bad = 0;
for (const file of fs.readdirSync(folder).filter(f => /\.(c|cpp)$/i.test(f)).sort()) {
    const name = file.replace(/\.\w+$/, ''), beside = kind => path.join(folder, name + kind);
    const models = lines(beside('.models')), by_compile = fs.existsSync(beside('.compile')), options = lines(beside('.options'));
    const ways = models.length ? models.map(model => ['i86', model]) : by_compile ? [['i386', ''], ['i86', '']] : [['i386', '']];
    for (const [its_target, model] of ways) {
        if (target && its_target !== target) continue;
        const where = path.join(place, name + its_target + model), expected = fs.existsSync(beside('.expected_' + its_target)) ? beside('.expected_' + its_target) : beside('.expected');
        fs.mkdirSync(where);
        fs.copyFileSync(path.join(folder, file), path.join(where, file));
        const from = Date.now();
        let made;
        if (by_compile) {
            made = start(program, ['compile', '--target', its_target, ...lines(beside('.compile')), '-zq', `-fo=${name}.obj`, file], where);
            if (made.status === 0) made = start(program, ['link', '--target', its_target, '/nologo', ...(its_target === 'i86' ? [name + '.obj;'] : [...options, name + '.obj'])], where);
        } else made = start(program, ['cl', '--target', its_target, '/nologo', ...(model ? ['/A' + model] : []), file, ...options], where);
        const time = Date.now() - from;
        const exe = path.join(where, name + '.exe');
        let fault = '', done = 'built';
        if (made.status !== 0 || !fs.existsSync(exe)) fault = `not built (exit ${made.status})\n${made.stdout ?? ''}${made.stderr ?? ''}${made.error ?? ''}`;
        if (!fault && fs.existsSync(expected) && its_target === 'i86' && !fs.existsSync(emulator)) fault = `cannot be run: there is no ${emulator}`;
        if (!fault && fs.existsSync(expected)) {
            const given = lines(beside('.words'));
            const ran = its_target === 'i386' ? start(exe, given, where) : start(emulator, [exe, where, ...given], where);
            const got = `${plain(ran.stdout ?? '')}${its_target === 'i386' ? '' : plain(ran.stderr ?? '')}exit ${ran.status}\n`, wanted = plain(fs.readFileSync(expected, 'latin1'));
            if (got !== wanted) fault = `does something else\n--- expected\n${wanted}--- done\n${got}`;
            done = 'built and run';
        }
        console.log(`${fault ? 'FAIL' : 'ok  '}  ${file}${model ? ` (${model})` : ''}  ${fault || done}  ${time} ms`);
        fault ? ++bad : ++good;
    }
}
if (keep) console.log(place);
else fs.rmSync(place, { recursive: true, force: true });
console.log(`${good} good, ${bad} not`);
process.exit(bad || !good ? 1 : 0);
