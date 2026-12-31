// The last line of the lists in config/knowledge/windows/declarations: the number of the lines before it and their checksum, by which
// CodeBreaker sees that a list is whole (subsystems/Symbols, windows_declarations). To be run after a list was changed by hand.
//
//     node tools/tests/windows_lists.cjs            renews the last line of each list
//     node tools/tests/windows_lists.cjs --check    only says which do not fit their lines; ends with 1 if there is one
'use strict';
const fs = require('fs');
const path = require('path');
const crypto = require('crypto');

const folder = path.join(__dirname, '..', '..', 'config', 'knowledge', 'windows', 'declarations');
const isOnlyCheck = process.argv.includes('--check');
let wrong = 0;
for (const name of ['windows32.txt', 'windows16.txt', 'declared32.txt', 'declared16.txt']) {
    const file = path.join(folder, name);
    const text = fs.readFileSync(file).toString('latin1').replace(/\r\n/g, '\n');
    const entries = text.split('\n').filter((line) => line && !line.startsWith('end\t')).map((line) => line + '\n');
    const bytes = Buffer.from(entries.join(''), 'latin1');
    const whole = entries.join('') + `end\t${entries.length}\t${crypto.createHash('sha256').update(bytes).digest('hex')}\n`;
    if (whole === text) continue;
    ++wrong;
    if (!isOnlyCheck) fs.writeFileSync(file, whole, 'latin1');
    console.log(`${name}: ${isOnlyCheck ? 'the last line does not fit the lines before it' : `renewed, ${entries.length} lines`}`);
}
process.exitCode = isOnlyCheck && wrong ? 1 : 0;
