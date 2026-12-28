[Documentation](../README.md) / [Windows 95](README.md) / Signed encryption

# The encryption file Windows 95 only accepts signed

`RSABASE.DLL` is the one file of Windows 95 that cannot simply be replaced by a rebuilt one: Windows checks Microsoft's signature of it
before it uses it. This page says how the check works, why a correct rebuild is refused, what was done about it, and how it was tested.
Everything here was read from the files of Windows 95 4.00.950 C and tried in it on 2026-12-27, unless a line says otherwise.

**Jump to:** [In short](#in-short) · [The files](#the-files) · [The check](#the-check-step-by-step) · [The keys](#the-keys) ·
[Ways out](#the-ways-out-and-why-this-one) · [What changes](#what-is-changed) · [Doing it again](#doing-it-again) · [Proof](#proof) ·
[Limits](#limits)

## In short

- Windows 95 has two of Microsoft's public keys. A file signed with either one is accepted.
- Its own `RSABASE.DLL` is signed with the first. No file on the installed Windows 95 was found that needs the second.
- Our `ADVAPI32.DLL` keeps Microsoft's first key and has **our own key in the second place**. Our `RSABASE.DLL` is signed with ours.
- So both work: Microsoft's original file, and our rebuilt one. A file changed by a single bit is still refused.

## The files

| File | Its part |
|---|---|
| `ADVAPI32.DLL` | Programs ask it for encryption (`CryptAcquireContext`). It holds the two public keys, checks the signature and loads the provider |
| `RSABASE.DLL` | The provider, "Microsoft Base Cryptographic Provider v1.0": MD5, SHA, RC4, RSA and the rest. It holds a copy of the first key too |
| `SIGRES.EXE` | Not a program to run: a container with the 128 bytes of the signature |
| The registry | `HKLM\SOFTWARE\Microsoft\Cryptography\Defaults\Provider\Microsoft Base Cryptographic Provider v1.0`: `Image Path`, `Type`, `Signature` |

The signature cannot be inside `RSABASE.DLL`, because the whole file is hashed: putting it in would change the hash.

## The check, step by step

**When it is registered** (`regsvr32 /s rsabase.dll`, a `RunOnce` entry of the first start), `RSABASE.DLL`:

1. takes the signature from `SIGRES.EXE`;
2. checks *itself* against it, with its own copy of the first key;
3. writes `Image Path`, `Type` and `Signature` to the registry, reads the signature back and checks it once more.

If that fails, it says "The rsabase.dll that is being installed doesn't match the signature file or the value in the registry".

**When a program asks for encryption**, `ADVAPI32.DLL`:

1. reads `Image Path` and `Signature` from the registry;
2. computes the MD5 of the whole file on the disk;
3. unscrambles its two keys, the first time only;
4. opens the signature with the first key and compares; if that does not match, does the same with the second;
5. loads the file if one matched. If not, the call fails with `80090006`, `NTE_BAD_SIGNATURE`.

What a signature opens to is 128 bytes, highest first:

```text
00 01 FF FF ... FF 00  <the 16 bytes of the MD5, last byte first>
```

This is PKCS #1's padding for signatures without the usual name of the hash in front of it. In memory and in the files the numbers are
stored lowest byte first. `ADVAPI32.DLL` compares the hash, the `00` before it and the `00 01` on top; it does not look at the `FF`s.

## The keys

| | |
|---|---|
| Kind | RSA, 1024 bits, public exponent 65537 |
| Form | 156 bytes: a 20-byte header that starts with `RSA1`, the number (128 bytes), 8 zero bytes |
| Hiding | RC4 with a 5-byte key that is in the same file; each stored key uses it with a different byte XORed in (0 for the first, 2 for the second) |

The scrambling hides the keys from a search of the file. It protects nothing: public keys are not secret, and the way to unscramble them
is beside them.

The same arrangement is known from Windows NT 4.0. Service Pack 5 shipped with names left in it: the first key was called `_KEY` and the
second `_NSAKEY`, found by Andrew Fernandes in 1999. Microsoft called the second a backup for the first. Fernandes pointed out that the
second key can be replaced with one's own, which is what is done here
([Wikipedia](https://en.wikipedia.org/wiki/NSAKEY)). Whether Windows 95's second key is the same number was not compared.

## Why a correct rebuild is refused

A signature is a hash that only one party can lock. Anyone can open it with the public key and compare; making one needs the private key,
which Microsoft never published. A rebuilt `RSABASE.DLL` does the same work but has other bytes, so it has another MD5, and there is no
signature for that MD5. A rebuild with exactly the original's bytes would pass, since its MD5 would be the same.

## The ways out, and why this one

| Way | Verdict |
|---|---|
| Work out Microsoft's private key | Not possible for us. The largest RSA number of the public challenge that has been factored has 829 bits (2020) |
| Make our file have Microsoft's MD5 | Not possible in practice. MD5 is broken for making two *new* files alike, not for meeting the hash of a given one |
| Rebuild `RSABASE.DLL` byte for byte | Would work with no other change. Very hard for a whole file |
| Remove the check from `ADVAPI32.DLL` | Easy, but Windows would then load any file as its encryption provider, and the code would no longer be the original's |
| Put our key in the **first** place | Microsoft's own `RSABASE.DLL` would be refused |
| **Put our key in the second place** | Chosen. The code stays as it was; only data changes; both files work |

## What is changed

Three files, 128 bytes in each, and no code:

| File | Change |
|---|---|
| our `ADVAPI32.DLL` | the number in the second key is ours. The first key is untouched |
| our `RSABASE.DLL` | the number in its own copy of the first key is ours: it checks itself when it is registered |
| our `SIGRES.EXE` | the signature is ours |

This is the one place where a rebuilt file differs from the original **on purpose**. A comparison with the original's data will report it.

## Doing it again

The tool and the test program are in the private Windows 95 source, `tools/signing`:

```powershell
node sign_provider.js KEY.pem ORIGINALS OUT advapi32.dll rsabase.dll sigres.exe
```

`ORIGINALS` is the folder with Microsoft's three files, the last three are the rebuilt ones. It makes a key if `KEY.pem` is not there,
writes the three files to `OUT`, and does so only after checking them from their bytes as Windows does.

- **Sign last.** Any rebuild of `RSABASE.DLL`, and any later change to it, needs a new signature. The three files belong together: always
  replace all three.
- **The private key** stays on the computer, in `design/codebreaker/keys`, which Git ignores. If it is lost, make a new one and sign again.
  Nothing else depends on it. It must not be published: whoever has it can sign a file that this Windows accepts.
- **On an installed Windows**, run `regsvr32 rsabase.dll` after replacing the files. The registry has the old signature until then.

## Proof

`crytest.exe` uses the encryption as a program would: random numbers, MD5 of `abc` against the published value, an RC4 key from a
password, encrypting, decrypting, an RSA key pair, signing, and checking a right and a wrong signature. Each row is Windows 95 started
on a fresh copy of the installed disk, `regsvr32 rsabase.dll`, then `crytest`:

| `ADVAPI32.DLL` | `RSABASE.DLL` and `SIGRES.EXE` | Registering | `crytest` |
|---|---|---|---|
| Microsoft's | Microsoft's | succeeded | all good |
| ours, both keys | **ours, signed with our key** | succeeded | all good |
| ours, both keys | Microsoft's | succeeded | all good |
| ours, both keys | ours, one bit changed after signing | refused | refused, `80090006` |
| Microsoft's | ours, signed with our key | succeeded | refused, `80090006` |

The bytes encrypted with the same password were the same in the first three rows (`E137A528 412C1D51` first). The last row shows that it
is our key that lets our file in, not a check that lets everything in.

The same with Windows' real first start: a disk as Setup leaves it before the first start, with 96 rebuilt files in place, these three among
them. Windows registered the provider by itself, the registry had our signature and not Microsoft's, the desktop came up clean, and
`crytest` was all good. When the files are replaced *after* that first start, encryption fails until `regsvr32` has run.

Two mistakes of the test itself, for the next one who writes such a test:

- This version does not take a hash again once its value was read or it was signed (`8009000C`, `NTE_BAD_HASH_STATE`). Microsoft's files
  failed the first `crytest` in the same places as ours: run the original beside the rebuilt one before looking for a fault.
- The first "changed" file was not changed at all, because the text to change was not in it, and it passed. Compare the files before
  trusting a test that something is refused.

## Limits

- A provider signed only with Microsoft's **second** key would be refused by our `ADVAPI32.DLL`. All programs and libraries of the
  installed system under 3 MB were searched for copies of the keys, and only `ADVAPI32.DLL` and `RSABASE.DLL` have them. Providers
  published later were not looked at.
- The first tests put the three files on the disk after Setup had copied Microsoft's. Since 2026-12-28 Setup has copied ours from the CD
  too: every step of the same test program was right on that disk.
- `RSABASE.DLL` has a second key of its own, another number; what it is for was not looked into. It is unchanged.
- 1024-bit RSA with MD5 is no protection by today's standards. It is kept because Windows 95 checks nothing else.
