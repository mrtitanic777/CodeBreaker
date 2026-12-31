// Compares the macros of config/knowledge/windows/declarations/declared32.txt (declared16.txt with --16) with those of a Windows SDK.
//
//   node tools/tests/windows_macros.cjs CL.EXE "FOLDER;FOLDER" [--16] [NAME ...]
//
// CL.EXE is Microsoft's compiler, the folders hold the SDK's headers; neither is in this repository. Each macro with parameters is
// compiled twice over the same headers, once as the SDK has it and once with the list's text in its place, and the code is compared.
// In 32 bits a macro of numbers whose code differs is then run on many numbers, both forms in one console program.
// Exit code: 0 when no macro has another result or is refused as the list has it alone.
"use strict";
const fs = require("fs"), os = require("os"), path = require("path"), { spawnSync } = require("child_process");

const args = process.argv.slice(2), is16 = args.includes("--16"), [cl, folders, ...names] = args.filter(a => a !== "--16");
if (!cl || !folders) {
    console.log('node tools/tests/windows_macros.cjs CL.EXE "FOLDER;FOLDER" [--16] [NAME ...]');
    process.exit(2);
}
const root = path.resolve(__dirname, "../.."), work = fs.mkdtempSync(path.join(os.tmpdir(), "cb_macros_"));
process.on("exit", () => fs.rmSync(work, { recursive: true, force: true }));
const bin = path.dirname(path.resolve(cl));
const env = { PATH: bin, INCLUDE: folders, LIB: path.join(bin, "..", "LIB"), TMP: work, TEMP: work, SystemRoot: process.env.SystemRoot };

const headers = (is16 ? "windows commctrl mmsystem prsht ver ddeml commdlg shellapi"
                      : "windows commctrl tapi winsock winperf nb30 ddeml dde dlgs lzexpand winspool commdlg shellapi mmsystem winsvc mcx imm prsht rpc rpcndr ole2").split(" ");
const prefix = "#define STRICT\n" + headers.map(h => `#include <${h}.h>\n`).join("");
const far = is16 ? "FAR " : "";
const declared = `extern LRESULT CALLBACK f0(HWND, int, NMHDR ${far}*);\nstruct rec { char a; long b; short c; };\n`;

// what a macro is asked with when numbers and handles as arguments make no sense
const cases = {
    FIELD_OFFSET: "long f(void) { return FIELD_OFFSET(struct rec, b) + FIELD_OFFSET(struct rec, c); }",
    FIELDOFFSET: "long f(void) { return FIELDOFFSET(struct rec, b) + FIELDOFFSET(struct rec, c); }",
    CONTAINING_RECORD: "struct rec *f(short *p) { return CONTAINING_RECORD(p, struct rec, c); }",
    DECLARE_HANDLE: "DECLARE_HANDLE(HTHING); HTHING g; HTHING f(HTHING a) { g = a; return a; }",
    DECLARE_HANDLE32: "DECLARE_HANDLE32(HTHING); HTHING g; HTHING f(HTHING a) { g = a; return a; }",
    DECLARE_OPAQUE32: "DECLARE_OPAQUE32(HTHING); HTHING g; HTHING f(HTHING a) { g = a; return a; }",
    DefHookProc: `HHOOK hook; LRESULT f(int n, WPARAM w, LPARAM l) { return DefHookProc(n, w, l, &hook); }`,
    POINTSTOPOINT: "void f(POINT *p, POINTS s) { POINTSTOPOINT(*p, s); }",
    POINTTOPOINTS: "LONG f(POINT p) { return (LONG)POINTTOPOINTS(p); }",
    timerclear: "void f(struct timeval *t) { timerclear(t); }",
    timerisset: "int f(struct timeval *t) { return timerisset(t) != 0; }",
    timercmp: "int f(struct timeval *t, struct timeval *u) { return timercmp(t, u, <); }",
    RpcExcept: "int g(void); int f(void) { RpcTryExcept return g(); RpcExcept(g()) return 2; RpcEndExcept }",
    RpcExceptionCode: "int g(void); long f(void) { __try { return g(); } __except (1) { return RpcExceptionCode(); } }",
    RpcAbnormalTermination: "int g(int); int f(void) { __try { g(1); } __finally { g(RpcAbnormalTermination()); } return 0; }",
    NDRSContextValue: "void *f(NDR_SCONTEXT c) { return NDRSContextValue(c); }",
    MIDL_ascii_strlen: "long f(char *a) { return MIDL_ascii_strlen(a); }",
    MIDL_ascii_strcpy: "void f(char *a, char *b) { MIDL_ascii_strcpy(a, b); }",
    MIDL_memset: "void f(char *a, int b, unsigned c) { MIDL_memset(a, b, c); }",
    NdrFieldOffset: "long f(void) { return NdrFieldOffset(struct rec, b) + NdrFieldOffset(struct rec, c); }",
    NdrFieldPad: "long f(void) { return NdrFieldPad(struct rec, b, a, char); }",
    NdrFcShort: "unsigned char f[] = { NdrFcShort(0x1234) }; int g(void) { return f[0]; }",
    NdrFcLong: "unsigned char f[] = { NdrFcLong(0x12345678) }; int g(void) { return f[0]; }",
    OLESTR: "const OLECHAR *f(void) { return OLESTR(\"a\"); }",
    IsEqualIID: "int f(IID *a, IID *b) { return IsEqualIID(a, b) != 0; }",
    IsEqualCLSID: "int f(IID *a, IID *b) { return IsEqualCLSID(a, b) != 0; }",
    LISet32: "void f(LARGE_INTEGER *a, long b) { LISet32(*a, b); }",
    ULISet32: "void f(ULARGE_INTEGER *a, long b) { ULISet32(*a, b); }",
    LHashValOfName: "ULONG f(LCID a, OLECHAR *b) { return LHashValOfName(a, b); }",
    V_UNION: "long f(VARIANT *v) { return V_UNION(v, lVal); }",
};
// the body of `unsigned long NAME(long a, long b, long c, long d)` for macros that work on memory
const sets = "fd_set s; unsigned i; unsigned long r; s.fd_count = (unsigned)(a & 7); for (i = 0; i < 8; i++) s.fd_array[i] = (SOCKET)((b >> (i * 4)) & 3);";
const runs = {
    FD_CLR: `${sets} FD_CLR((SOCKET)(c & 3), &s); r = s.fd_count; for (i = 0; i < s.fd_count; i++) r = r * 5 + (unsigned long)s.fd_array[i]; return r;`,
    FD_SET: `${sets} FD_SET((SOCKET)(c & 3), &s); r = s.fd_count; for (i = 0; i < s.fd_count; i++) r = r * 5 + (unsigned long)s.fd_array[i]; return r;`,
    POINTSTOPOINT: "POINT p; POINTS s; s.x = (short)a; s.y = (short)b; POINTSTOPOINT(p, s); return (unsigned long)(p.x * 7 + p.y * 65537);",
};

const file = is16 ? "declared16.txt" : "declared32.txt";
const macros = fs.readFileSync(path.join(root, "config/knowledge/windows/declarations", file), "utf8").split(/\r?\n/).map(l => l.split("\t"))
    .filter(c => c[0] === "M" && c[3] && (!names.length || names.includes(c[1])))
    .map(c => ({ name: c[1], parameters: c[3].replace(/[()\s]/g, "").split(",").filter(Boolean), text: `${c[1]}${c[3]} ${c[4] || ""}` }))
    .filter((m, at, all) => !all.some((other, later) => later > at && other.name === m.name));   // twice: for Unicode or resources first, then the usual one

function compiled(text, name = "a") {
    const object = path.join(work, name + ".obj");
    fs.writeFileSync(path.join(work, name + ".c"), text);
    fs.rmSync(object, { force: true });
    const options = is16 ? ["/G3", "/Zp1", "/Od", "/f-", "/Gs"] : ["/D_X86_", "/DWINVER=0x400"];
    const r = spawnSync(cl, ["/nologo", "/c", "/W0", ...options, `/Fo${name}.obj`, `${name}.c`], { cwd: work, env, encoding: "latin1", timeout: 60000, windowsHide: true });
    if (!fs.existsSync(object)) return { refused: (String(r.stdout).match(/error.*/) || [String(r.stdout) + String(r.stderr) + (r.error || "")])[0].trim() };
    const b = fs.readFileSync(object), code = [];
    if (is16) {
        for (let at = 0; at + 3 <= b.length; at += 3 + b.readUInt16LE(at + 1))
            if (b[at] === 0xa0) code.push(b.subarray(at + 3, at + 2 + b.readUInt16LE(at + 1)));   // LEDATA without its check sum
    } else {
        for (let i = 0; i < b.readUInt16LE(2); i++) {
            const s = 20 + 40 * i, at = b.readUInt32LE(s + 20);
            if (b.readUInt32LE(s + 36) & 0x20) code.push(b.subarray(at, at + b.readUInt32LE(s + 16)));
        }
    }
    return { code: Buffer.concat(code) };
}

const ours = m => `#undef ${m.name}\n#define ${m.text}\n`, theirs = m => `#ifndef ${m.name}\n#error not a macro here\n#endif\n`;

function questions(m) {
    if (cases[m.name]) return [cases[m.name]];
    if (/^WINOLE\w+_$/.test(m.name)) return [`${m.name}(long) g(long a); long f(long a) { return g(a); }`];
    if (/^STD\w+_$/.test(m.name)) return [`${m.name}(long) f(long a) { return a; }`];
    if (/^V_/.test(m.name)) return [`void f(VARIANT *v, VARIANT *w) { ${m.name}(v) = ${m.name}(w); }`, `long f(VARIANT *v) { return (long)${m.name}(v); }`];
    const window = p => /^(window|parent)$/.test(p), handle = { instance: "(HINSTANCE)0", list: "(HIMAGELIST)0", function: "f0", memory: "(HGLOBAL)0", resource: "(HGLOBAL)0" };
    const wordy = /^(low|high|w|a|b|x|y|across|down|flags|index|column|which)$/;
    const ways = [(p, i) => "v" + (i % 3), () => "0", (p, i) => wordy.test(p) ? (is16 ? "(int)" : "") + "v" + (i % 3) : "0", p => handle[p] || "0",
                  p => handle[p] || (/POINT/.test(m.name) ? "v1" : /name|text|string/.test(p) ? '"a"' : "0")];
    const out = [];
    for (const way of ways) {
        const call = `${m.name}(${m.parameters.map((p, i) => window(p) ? "window" : way(p, i)).join(", ")})`;
        out.push(`long f(HWND window, DWORD v0, DWORD v1, DWORD v2) { return (long)(${call}); }`, `void f(HWND window, DWORD v0, DWORD v1, DWORD v2) { ${call}; }`);
    }
    return out;
}

// both forms on 40,000 sets of numbers; the numbers that differ first, or null when the macro is not one of numbers
function ran(m) {
    const body = runs[m.name] || `return (unsigned long)(${m.name}(${m.parameters.map((p, i) => "abcd"[i]).join(", ")}));`;
    if (is16 || m.parameters.length > 4) return null;
    const head = "(long a, long b, long c, long d)", make = (f, x) => compiled(`${prefix}${x}unsigned long ${f}${head} { ${body} }\n`, f);
    if (make("theirs", "").refused || make("ours", ours(m)).refused) return null;
    const main = `extern int printf(const char *, ...);\nunsigned long theirs${head}, ours${head};\nstatic unsigned long r = 12345;
static long next(int bytes) { r = r * 1103515245 + 12345; return bytes ? (long)((r >> 16) & 0xff) : (long)(r ^ (r << 13)); }
int main(void) { long i; for (i = 0; i < 40000; i++) { long a = next(i & 1), b = next(i & 1), c = next(i & 1), d = next(i & 1);
if (theirs(a, b, c, d) != ours(a, b, c, d)) { printf("a=%lx b=%lx c=%lx d=%lx: %lx, the list %lx", a, b, c, d, theirs(a, b, c, d), ours(a, b, c, d)); return 1; } }
printf("same"); return 0; }\n`;
    if (compiled(main, "main").refused) return null;
    spawnSync(path.join(bin, "LINK.EXE"), ["/nologo", "/subsystem:console", "/out:run.exe", "main.obj", "theirs.obj", "ours.obj", "wsock32.lib"], { cwd: work, env, encoding: "latin1", windowsHide: true });
    if (!fs.existsSync(path.join(work, "run.exe"))) return null;
    const r = spawnSync(path.join(work, "run.exe"), [], { cwd: work, encoding: "latin1", timeout: 20000, windowsHide: true });
    fs.rmSync(path.join(work, "run.exe"), { force: true });
    return r.stdout || null;
}

const found = { "same code": [], "other code, same results": [], "other code, not run": [], "other results": [], "refused as the list has it alone": [], "refused as the SDK has it alone": [], "not a macro of this SDK": [], "could not be asked": [] };
for (const m of macros) {
    let kind = "could not be asked", note = "";
    for (const q of questions(m)) {
        const a = compiled(prefix + theirs(m) + declared + q + "\n");
        if (/not a macro here/.test(a.refused || "")) { kind = "not a macro of this SDK"; break; }
        const b = compiled(prefix + ours(m) + declared + q + "\n");
        if (a.refused && b.refused) { note = `: ${a.refused}`; continue; }
        if (a.refused || b.refused) { kind = a.refused ? "refused as the SDK has it alone" : "refused as the list has it alone"; note = `: ${a.refused || b.refused}`; break; }
        note = "";
        if (a.code.equals(b.code)) { kind = "same code"; break; }
        const r = ran(m);
        kind = r === null ? "other code, not run" : r === "same" ? "other code, same results" : "other results";
        if (kind === "other results") note = `: ${r}`;
        break;
    }
    found[kind].push(m.name + note);
}
console.log(`${file}: ${macros.length} macros with parameters`);
for (const [kind, list] of Object.entries(found)) console.log(`${kind}: ${list.length}${kind === "same code" || !list.length ? "" : "\n  " + list.join("\n  ")}`);
process.exit(found["other results"].length || found["refused as the list has it alone"].length ? 1 : 0);
