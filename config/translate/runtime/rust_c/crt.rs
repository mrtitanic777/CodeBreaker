// The runtime of the Rust that CodeBreaker writes for C programs: the pieces of C's library a translated program calls, and the buffered standard output
// they share. A C string is a pointer to bytes with a NUL last, as the program's own code treats it; memory is what `malloc` hands out (zeroed, with its
// size kept in front so `free` can give it back).
#![allow(dead_code)]

use std::alloc::{alloc_zeroed, dealloc, Layout};
use std::io::Write;
use std::sync::Mutex;

static OUT: Mutex<Vec<u8>> = Mutex::new(Vec::new());

fn put(bytes: &[u8]) {
    let mut out = OUT.lock().unwrap();
    out.extend_from_slice(bytes);
    if out.len() > 1 << 16 {
        let mut stdout = std::io::stdout().lock();
        let _ = stdout.write_all(&out);
        out.clear();
    }
}

/// Writes what the program printed so far.
pub fn flush() {
    let mut out = OUT.lock().unwrap();
    let mut stdout = std::io::stdout().lock();
    let _ = stdout.write_all(&out);
    let _ = stdout.flush();
    out.clear();
}

/// Ends the program with a status, after flushing what it printed.
pub fn exit(code: i32) -> ! {
    flush();
    std::process::exit(code)
}

unsafe fn bytes_of(p: *const u8) -> &'static [u8] {
    if p.is_null() {
        return b"(null)";
    }
    let mut n = 0;
    while *p.add(n) != 0 {
        n += 1;
    }
    std::slice::from_raw_parts(p, n)
}

pub unsafe fn putchar(c: i32) -> i32 {
    put(&[c as u8]);
    c as u8 as i32
}

pub unsafe fn puts(p: *const u8) -> i32 {
    put(bytes_of(p));
    put(b"\n");
    1
}

pub unsafe fn strlen(p: *const u8) -> u64 {
    bytes_of(p).len() as u64
}

pub unsafe fn strcmp(a: *const u8, b: *const u8) -> i32 {
    let (x, y) = (bytes_of(a), bytes_of(b));
    match x.cmp(y) {
        std::cmp::Ordering::Less => -1,
        std::cmp::Ordering::Equal => 0,
        std::cmp::Ordering::Greater => 1,
    }
}

pub unsafe fn strcpy(dst: *mut u8, src: *const u8) -> *mut u8 {
    let n = bytes_of(src).len() + 1;
    std::ptr::copy(src, dst, n);
    dst
}

pub unsafe fn memset(p: *mut u8, c: i32, n: usize) -> *mut u8 {
    std::ptr::write_bytes(p, c as u8, n);
    p
}

pub unsafe fn memcpy(dst: *mut u8, src: *const u8, n: usize) -> *mut u8 {
    std::ptr::copy(src, dst, n);
    dst
}

const HEADER: usize = 16;

pub unsafe fn malloc(n: usize) -> *mut u8 {
    let layout = Layout::from_size_align(n + HEADER, HEADER).unwrap();
    let p = alloc_zeroed(layout);
    *(p as *mut usize) = n;
    p.add(HEADER)
}

pub unsafe fn free(p: *mut u8) {
    if p.is_null() {
        return;
    }
    let base = p.sub(HEADER);
    let n = *(base as *mut usize);
    dealloc(base, Layout::from_size_align(n + HEADER, HEADER).unwrap());
}

pub unsafe fn atoi(p: *const u8) -> i32 {
    let s = bytes_of(p);
    let mut i = 0;
    while i < s.len() && (s[i] == b' ' || s[i] == b'\t' || s[i] == b'\n') {
        i += 1;
    }
    let mut neg = false;
    if i < s.len() && (s[i] == b'-' || s[i] == b'+') {
        neg = s[i] == b'-';
        i += 1;
    }
    let mut v: i64 = 0;
    while i < s.len() && s[i].is_ascii_digit() {
        v = v.wrapping_mul(10).wrapping_add((s[i] - b'0') as i64);
        i += 1;
    }
    (if neg { -v } else { v }) as i32
}

/// One argument of `printf`: a number with its width in bits (so `%x` of a negative `int` prints 32 bits), a floating-point number or a string.
pub enum Arg {
    I(i64, u32),
    U(u64, u32),
    F(f64),
    S(*const u8),
}

macro_rules! from_signed {
    ($($t:ty),*) => {$(impl From<$t> for Arg { fn from(v: $t) -> Arg { Arg::I(v as i64, <$t>::BITS) } })*};
}
macro_rules! from_unsigned {
    ($($t:ty),*) => {$(impl From<$t> for Arg { fn from(v: $t) -> Arg { Arg::U(v as u64, <$t>::BITS) } })*};
}
from_signed!(i8, i16, i32, i64);
from_unsigned!(u8, u16, u32, u64);
impl From<f32> for Arg {
    fn from(v: f32) -> Arg {
        Arg::F(v as f64)
    }
}
impl From<f64> for Arg {
    fn from(v: f64) -> Arg {
        Arg::F(v)
    }
}
impl From<*mut i8> for Arg {
    fn from(v: *mut i8) -> Arg {
        Arg::S(v as *const u8)
    }
}
impl From<*const i8> for Arg {
    fn from(v: *const i8) -> Arg {
        Arg::S(v as *const u8)
    }
}
impl From<*mut u8> for Arg {
    fn from(v: *mut u8) -> Arg {
        Arg::S(v as *const u8)
    }
}
impl From<*const u8> for Arg {
    fn from(v: *const u8) -> Arg {
        Arg::S(v)
    }
}

fn as_signed(a: &Arg) -> i64 {
    match *a {
        Arg::I(v, _) => v,
        Arg::U(v, bits) => {
            if bits >= 64 {
                v as i64
            } else {
                ((v << (64 - bits)) as i64) >> (64 - bits)
            }
        }
        _ => panic!("printf: a number was expected"),
    }
}

fn as_unsigned(a: &Arg) -> u64 {
    match *a {
        Arg::I(v, bits) => {
            if bits >= 64 {
                v as u64
            } else {
                (v as u64) & ((1u64 << bits) - 1)
            }
        }
        Arg::U(v, _) => v,
        _ => panic!("printf: a number was expected"),
    }
}

fn pad(mut body: Vec<u8>, width: usize, left: bool, zero: bool, sign_len: usize) -> Vec<u8> {
    if body.len() >= width {
        return body;
    }
    let fill = width - body.len();
    if left {
        body.extend(std::iter::repeat(b' ').take(fill));
    } else if zero {
        let tail = body.split_off(sign_len);
        body.extend(std::iter::repeat(b'0').take(fill));
        body.extend(tail);
    } else {
        let mut v = vec![b' '; fill];
        v.extend(body);
        body = v;
    }
    body
}

fn exponent_form(v: f64, prec: usize, upper: bool) -> String {
    let s = format!("{:.*e}", prec, v);
    let (mantissa, exp) = s.split_once('e').unwrap();
    let e: i32 = exp.parse().unwrap();
    let text = format!("{}e{}{:02}", mantissa, if e < 0 { '-' } else { '+' }, e.abs());
    if upper {
        text.to_uppercase()
    } else {
        text
    }
}

fn general_form(v: f64, prec: usize, alt: bool, upper: bool) -> String {
    let p = if prec == 0 { 1 } else { prec };
    let probe = format!("{:.*e}", p - 1, v);
    let x: i32 = probe.split_once('e').unwrap().1.parse().unwrap();
    let mut text = if x >= -4 && x < p as i32 {
        format!("{:.*}", (p as i32 - 1 - x) as usize, v)
    } else {
        exponent_form(v, p - 1, upper)
    };
    if !alt {
        let (mant, rest) = match text.find(|c| c == 'e' || c == 'E') {
            Some(at) => (text[..at].to_string(), text[at..].to_string()),
            None => (text.clone(), String::new()),
        };
        let mant = if mant.contains('.') { mant.trim_end_matches('0').trim_end_matches('.').to_string() } else { mant };
        text = mant + &rest;
    }
    text
}

/// Formats as C's printf does: flags, width, precision, the length modifiers (which the arguments' own types make unnecessary) and the conversions
/// d i u x X o c s f F e E g G and %%.
pub unsafe fn printf(format: &[u8], args: &[Arg]) -> i32 {
    let mut b: Vec<u8> = Vec::new();
    let mut next = 0;
    let mut i = 0;
    while i < format.len() {
        let c = format[i];
        i += 1;
        if c != b'%' {
            b.push(c);
            continue;
        }
        let (mut left, mut plus, mut space, mut alt, mut zero) = (false, false, false, false, false);
        while i < format.len() {
            match format[i] {
                b'-' => left = true,
                b'+' => plus = true,
                b' ' => space = true,
                b'#' => alt = true,
                b'0' => zero = true,
                _ => break,
            }
            i += 1;
        }
        let mut width = 0usize;
        while i < format.len() && format[i].is_ascii_digit() {
            width = width * 10 + (format[i] - b'0') as usize;
            i += 1;
        }
        let mut prec: Option<usize> = None;
        if i < format.len() && format[i] == b'.' {
            i += 1;
            let mut p = 0usize;
            while i < format.len() && format[i].is_ascii_digit() {
                p = p * 10 + (format[i] - b'0') as usize;
                i += 1;
            }
            prec = Some(p);
        }
        while i < format.len() && b"hlLzjtqI".contains(&format[i]) {
            i += 1;
        }
        if i >= format.len() {
            break;
        }
        let conv = format[i];
        i += 1;
        if conv == b'%' {
            b.push(b'%');
            continue;
        }
        let arg = &args[next];
        next += 1;
        match conv {
            b'd' | b'i' => {
                let v = as_signed(arg);
                let mut digits = v.unsigned_abs().to_string();
                if let Some(p) = prec {
                    while digits.len() < p {
                        digits.insert(0, '0');
                    }
                }
                let sign = if v < 0 { "-" } else if plus { "+" } else if space { " " } else { "" };
                let text = format!("{}{}", sign, digits).into_bytes();
                b.extend(pad(text, width, left, zero && prec.is_none(), sign.len()));
            }
            b'u' | b'x' | b'X' | b'o' => {
                let v = as_unsigned(arg);
                let mut digits = match conv {
                    b'u' => v.to_string(),
                    b'x' => format!("{:x}", v),
                    b'X' => format!("{:X}", v),
                    _ => format!("{:o}", v),
                };
                if let Some(p) = prec {
                    while digits.len() < p {
                        digits.insert(0, '0');
                    }
                }
                let prefix = if alt && v != 0 { match conv { b'x' => "0x", b'X' => "0X", b'o' => "0", _ => "" } } else { "" };
                let text = format!("{}{}", prefix, digits).into_bytes();
                b.extend(pad(text, width, left, zero && prec.is_none(), prefix.len()));
            }
            b'c' => {
                b.extend(pad(vec![as_signed(arg) as u8], width, left, false, 0));
            }
            b's' => {
                let p = match *arg {
                    Arg::S(p) => p,
                    _ => panic!("printf: a string was expected"),
                };
                let mut s = bytes_of(p).to_vec();
                if let Some(n) = prec {
                    s.truncate(n);
                }
                b.extend(pad(s, width, left, false, 0));
            }
            b'f' | b'F' | b'e' | b'E' | b'g' | b'G' => {
                let v = match *arg {
                    Arg::F(v) => v,
                    _ => panic!("printf: a floating-point number was expected"),
                };
                let sign = if v.is_sign_negative() && !v.is_nan() { "-" } else if plus { "+" } else if space { " " } else { "" };
                let a = v.abs();
                let upper = conv.is_ascii_uppercase();
                let body = if a.is_nan() {
                    if upper { "NAN".to_string() } else { "nan".to_string() }
                } else if a.is_infinite() {
                    if upper { "INF".to_string() } else { "inf".to_string() }
                } else {
                    match conv {
                        b'f' | b'F' => format!("{:.*}", prec.unwrap_or(6), a),
                        b'e' | b'E' => exponent_form(a, prec.unwrap_or(6), upper),
                        _ => general_form(a, prec.unwrap_or(6), alt, upper),
                    }
                };
                let text = format!("{}{}", sign, body).into_bytes();
                b.extend(pad(text, width, left, zero && a.is_finite(), sign.len()));
            }
            _ => panic!("printf: the conversion %{} is not written", conv as char),
        }
    }
    put(&b);
    b.len() as i32
}
