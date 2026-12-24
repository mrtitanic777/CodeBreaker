[Documentation](../README.md) / [Xbox 360](README.md) / Cryptographic analysis

# Xbox 360 Cryptographic Analysis

A first-principles analysis of every cryptographic primitive the Xbox 360 uses,
tested against our own implementations in `drivers/Formats.Xbox/src/xbox/crypto/`. The test code and the key solver named below are not in
the repository, and no one else has reproduced the results. This page prints no keys.

This is not a vulnerability report. This is a catalog of what each primitive is,
how strong it is by modern standards, and where the real security boundaries lie.


## Summary

| Primitive | Bits | Avalanche | Key recovery | Verdict |
|-----------|------|-----------|-------------|---------|
| **RSA-2048** (boot sigs, keyvault) | 2048 | n/a | infeasible | **sound** |
| **AES-128** (XEX, memory enc) | 128 | perfect | infeasible | **sound** |
| **SHA-1** (boot digest inner) | 160 | perfect | collision known | **weakened** |
| **HMAC-SHA-1** (keyvault seal, keys) | 160 | perfect | infeasible | **sound** |
| **3DES** (XSM3 session) | 112 | perfect | infeasible (practical) | adequate |
| **RC4** (boot chain enc) | varies | n/a | bias attacks known | **weakened** |
| **rot_sum** (boot digest wrapper) | 256 | **3%** | n/a | **weak** |
| **Parve** (XSM3 ACR) | 64 | 50% (2 rounds) | 2^64 brute force | marginal |
| **chain_and_sum** (XSM3 ACR) | 62 | n/a | **2 messages** | **broken** |
| **SMC cipher** (firmware obfuscation) | 32 | total | **0 messages** (key is public) | **none** |
| **CPU key ECC** | n/a | n/a | n/a | error detection |
| **NAND page ECC** | n/a | n/a | n/a | error correction |
| **Memory tweak** (GF(2) white key) | 128 | per-block | requires white key | **sound** (fix_address) |
| **XOSC hash_1** (online auth) | 48 | perfect (SHA-1) | birthday at 2^24 | **weak** (rate-limited) |
| **XOSC hash_2** (online auth) | 160 | perfect (SHA-1) | infeasible | **sound** |
| **SRAM checksum** | 16 | weak | observable | integrity only |


## Layer 1: Boot Chain

### How it works

The boot chain is a sequence of loaders, each signed by the previous stage's key:
1BL (ROM) → CB → CD → CE → kernel. Each stage:
1. Decrypts the next stage: RC4 keyed by HMAC-SHA-1(nonce) under the previous key
2. Verifies the RSA-2048 signature over `rot_sum_sha(header + body)`

### RSA-2048 — sound

Standard PKCS#1 v1.5 signatures. The 1BL key is in ROM; each subsequent key is
inside the signed payload of the previous stage. 2048-bit RSA remains
computationally infeasible to factor. No weakness found or expected.

### rot_sum_sha — weak wrapper on sound SHA-1

**rot_sum** is a 256-bit accumulator:

```
State: (qw1, qw2, qw3, qw4) ∈ Z_{2^64}^4
For each 8-byte word t:
    qw2 += t,  qw4 -= t
    qw1 += carry(qw2+t),  qw3 -= borrow(qw4-t)
    qw2 = rotl(qw2, 29),  qw4 = rotl(qw4, 31)
```

**rot_sum_sha** = `SHA-1(rot_sum(m), rot_sum(m), m, ~rot_sum(m), ~rot_sum(m))`

**Measured properties** (100K trials, 512-byte messages):
- Avalanche: **3.0%** (ideal 50%) — a single-bit flip changes only ~8 of 256 output bits
- Position sensitivity: 26.5% (ideal 50%)
- Non-composable: rotations break additivity (0% matched in 1K trials)
- Carry/borrow: fires ~50% of steps (non-linear elements active but insufficient)
- Injective on 1-qword inputs (0 collisions in 2^24 exhaustive test)
- **Collision hunt (10M+ structured trials at bootloader sizes): 0 collisions found.**
  Tested random, low-weight, sliding-window, and high-carry inputs at 64–4096
  byte messages. Despite 3% avalanche, the 256-bit state space appears large
  enough that practical collision search is infeasible without algebraic
  exploitation of the rotation/carry structure.

**Analysis:** rot_sum is a checksum, not a hash. Its poor avalanche means the
SHA-1 prefix (`r ‖ r`) barely moves when the message changes — the wrapper adds
almost no constraint to a differential attack on SHA-1. However:
- The signed digest needs a **second preimage**, not a collision
- SHAttered (2017) achieves collisions, not second preimages
- The RSA signature prevents an attacker from signing anything

**Borrow-check anomaly:** The code checks `(t < qw4)` after qw4 has already been
decremented. This may be a bug in the original Xbox 360 code carried forward.

### RC4 — weakened but adequate in context

The boot chain derives RC4 keys as `first_16_bytes(HMAC-SHA-1(key, nonce))`.
RC4's known biases (Fluhrer-Mantin-Shamir, bar-mitzvah) affect the first ~256
bytes of output. The boot chain's data is short, so the most biased region is the
most used. In practice: the key derivation via HMAC-SHA-1 produces unbiased keys,
and the data encrypted (a few KB) is short enough that the biases don't
accumulate enough for a practical attack. The concern is theoretical.


## Layer 2: Keyvault

### HMAC-SHA-1 — sound

The keyvault is sealed with RC4 keyed by `first_16(HMAC-SHA-1(cpu_key, nonce))`,
then verified with `first_16(HMAC-SHA-1(cpu_key, body ‖ version))`. HMAC
construction is unaffected by SHA-1 collision attacks — HMAC's security proof
reduces to the compression function's pseudorandomness, not collision resistance.

### RSA-2048 keyvault signature — sound

`keyvault_verify` checks a PKCS#1 signature over selected keyvault fields using
the console's public key. Same RSA-2048 as the boot chain.


## Layer 3: Memory Encryption

### AES-128 in tweak mode — sound

Memory is encrypted per-16-byte block: `tweak ⊕ AES_decrypt(tweak ⊕ block)` where
the tweak is the white key multiplied by the block number in GF(2^128) using a
CRC-16 reduction polynomial. This is a variant of XTS-AES without the second key.

AES-128 is unbroken. The tweak construction provides semantic security per address.

**Tweak analysis:** The critical question is whether a zero tweak can occur,
which would reduce the scheme to raw AES (no address binding). The answer is no:
`fix_address` in `mem_crypto.hpp` adjusts the block number before the GF(2)
multiplication, ensuring the multiplicand is never zero. Without fix_address,
address 0 would produce a zero tweak and identical blocks at different offsets
would encrypt the same way. With it, the construction is **sound**.

### SRAM checksums — integrity only

16-bit checksums per 128-byte memory page. Big-endian words XOR'd with rotating
bit shifts (increment by 1 every 4 words). This detects accidental corruption,
not adversarial modification — 16 bits gives only a 1/65536 chance of an
undetected change.


## Layer 4: XSM3 (Controller Authentication)

XSM3 is the challenge-response protocol between a console and its USB accessories.
It uses three custom primitives chained together:

### 3DES-CBC — adequate

Standard 3DES with 2-key (16-byte key doubled to 24). 112-bit effective security.
Below the 128-bit modern floor but not practically broken. Used for session
encryption and MAC finalization.

### Parve — marginal (64-bit key)

Custom 8-round block cipher, 64-bit block, 64-bit key, 256-byte S-box.

**Measured properties** (100K trials):
- Input avalanche: **50.0%** (perfect)
- Key avalanche: **50.0%** (perfect)
- Full avalanche reached in **2 rounds** (1 round: 31%)
- 0 collisions in 10M random inputs

**XSM3 S-box characterization** (exhaustive analysis of `kSbox` in `xsm3_tables.inc`):
- **Not a permutation:** 168 unique output values out of 256 inputs. The value
  0x80 appears 7 times; many values appear 2–3 times. This means information is
  irreversibly lost per-byte, which is acceptable for a one-way MAC construction
  but would be fatal in a block cipher used for encryption.
- **Nonlinearity: 90** (AES S-box: 112, theoretical max for 8-bit: 120). Every
  output bit is non-affine. Adequate resistance to linear cryptanalysis.
- **Differential uniformity: 10** (AES S-box: 4, optimal). Higher than ideal —
  some input differences propagate deterministically — but Parve's 8 rounds and
  the rotate-left-1 diffusion compensate.
- **Fixed points:** 3 (S[x] = x); 0 negated fixed points
- **No affine output bits** — no bit is a linear function of the input

**Analysis:** Surprisingly well-designed. The S-box + rotate-left-1 combination
achieves perfect avalanche in just 2 of 8 rounds, leaving 6 rounds of margin.
The S-box trades bijectivity for a simpler construction — information loss per
byte is acceptable because Parve is a one-directional MAC, not a reversible
cipher. The 64-bit key is the only weakness — it's below the modern 128-bit
floor but requires a targeted brute-force attack.

### chain_and_sum — algebraically broken

Polynomial MAC over GF(2^31 − 1), the Mersenne prime M31.

**Measured properties:**
- Output: 62 effective bits (two 31-bit halves)
- Key: 62 effective bits (four values mod M31)

**Key recovery from 2 message-MAC pairs:** The MAC evaluates a degree-2
polynomial in the keys over GF(M31). Two known (message, MAC) pairs produce
4 equations in 4 unknowns — a quadratic system solvable in polynomial time.
This is a **complete algebraic break**.

**Solver (not in the repository):** the author implemented the algebraic key
recovery. By the author's notes, given two (message, MAC) pairs it recovers all
four keys (ab0, ab1, cd0, cd1) and checks them on fresh messages. The solver and
its results are not in the repository and have not been reproduced by anyone else.

**Practical impact:** Limited. chain_and_sum is used only inside XSM3's ACR
computation, where it processes a fixed 128-byte plaintext table (not
attacker-controlled data). The keys come from the keyvault. An attacker would
need to observe XSM3 sessions AND control the plaintext to exploit this, which
the protocol doesn't allow.


## Layer 5: SMC Firmware Obfuscation

### SMC cipher ("BuNy") — zero security

4-byte rolling-XOR cipher with **one fixed key**, the same in every console. The key is public and is not printed here.

**Properties:**
- Key space: 32 bits (but the key is public, so effectively 0)
- Key recovery: 4 bytes of known plaintext (XOR the ciphertext)
- Error propagation: total (no self-synchronization)
- Feedback: multiplication by 251 (prime), weakly non-linear

**This is not cryptography.** It's obfuscation to prevent casual reading of SMC
firmware from raw NAND dumps. Every Xbox 360 ever made uses the same key. The
scene has known this since the console's launch.


## Layer 6: XOSC (Online Authentication)

The XOSC module in `mem_crypto.hpp` provides two hash functions used for
online authentication with Microsoft's servers.

### hash_1_digest — weak (48-bit truncation)

`hash_1_digest` computes a full SHA-1 over the input but returns only the
**first 6 bytes (48 bits)** of the digest. This means:

- Birthday bound: **2^24 ≈ 16 million** messages to find a collision (50% probability)
- Second preimage: 2^48 ≈ 281 trillion messages

**Practical impact:** Limited by rate. These hashes go to Microsoft's LIVE
servers, which limit how fast you can submit authentication challenges. At
even 1000 requests/second, the birthday bound takes ~4.6 hours — but
Microsoft would throttle or ban well before that. The weakness is real but
the protocol's rate-limiting saves it in practice.

### hash_2_digest — sound

`hash_2_digest` returns a full 160-bit SHA-1 digest. No truncation weakness.
Birthday bound at 2^80, second preimage at 2^160. Sound by modern standards.


## Layer 7: CPU Key

### CPU key ECC — error detection, not crypto

A 128-bit CPU key has 106 information bits and 22 ECC bits (Hamming weight
exactly 53 in the information portion). The ECC is a custom polynomial code.
This detects read errors from eFuses, not adversarial modification — the
key's secrecy comes from being fused into silicon.


## Attack Surface Map

| Attack goal | What stops it | Weakest link | Effort |
|-------------|--------------|-------------|--------|
| Forge a bootloader | RSA-2048 + rot_sum_sha | rot_sum (3% avalanche) | infeasible (need 2nd preimage) |
| Decrypt a bootloader | HMAC-SHA-1 key derivation | RC4 biases | theoretical |
| Read a keyvault | CPU key + HMAC-SHA-1 | need the CPU key | need physical access |
| Clone a controller | XSM3 (3DES + Parve + chain_and_sum) | chain_and_sum (2-msg break) | need keyvault keys |
| Patch SMC firmware | Nothing (key is public) | — | trivial |
| Forge XOSC hash_1 | 48-bit SHA-1 truncation | birthday at 2^24 | rate-limited by LIVE |
| Run unsigned code | Boot chain check | RGH glitch | practical (hardware) |


## Conclusions

1. **The standard primitives are sound.** RSA-2048, AES-128, HMAC-SHA-1, and
   3DES do their jobs. The console's security, to the extent it holds, rests on
   these.

2. **The custom primitives range from adequate to broken.**
   - Parve: surprisingly good (perfect avalanche in 2 rounds, non-permutation
     S-box with nonlinearity 90), limited by its 64-bit key
   - rot_sum: poor hash (3% avalanche, 0 collisions in 10M+ trials), but the
     RSA layer above it compensates
   - chain_and_sum: algebraically broken in 2 messages (by the algebra above;
     the author's key solver is not in the repository)
   - SMC cipher: zero security (hardcoded key)

3. **The real security model is defense in depth.** No single primitive failure
   breaks the console. The boot chain falls to RGH (a hardware attack that
   bypasses the hash entirely), not to any cryptographic weakness.

4. **rot_sum is the most interesting finding.** A 256-bit function with 3%
   avalanche is indistinguishable from a checksum. It adds almost nothing to
   SHA-1's collision resistance. If a SHA-1 second-preimage attack ever becomes
   practical, rot_sum will not save the boot chain.

5. **SHA-1's weakness matters but isn't exploitable today.** The boot chain needs
   a second preimage (not a collision), and no published attack achieves that.
   The day that changes, the Xbox 360's boot chain falls — rot_sum won't help.

6. **XOSC hash_1 is the quietest weakness.** Only 48 of SHA-1's 160 bits are
   used, putting the birthday bound at 16 million messages. Microsoft's rate
   limiting saves it — but the margin is thinner than it looks.

7. **The memory encryption tweak is sound.** A subtle `fix_address` function
   prevents the zero-tweak degenerate case. Without it, address 0 would
   produce identical ciphertext for identical plaintext at different offsets.


## Methodology

Each custom primitive was reimplemented standalone and tested with:
- Avalanche: flip one input bit, measure output bit changes (100K+ trials)
- Differential propagation: change one word, trace which accumulators change
- Injectivity: exhaustive search over small input spaces
- Zero-output search: random search for degenerate outputs
- Position sensitivity: same value at different positions
- Birthday collision search: random inputs, check for output collisions
- Carry/borrow frequency: how often non-linear elements fire
- Composability: does f(A‖B) relate to f(A) and f(B)?
- Round reduction: avalanche vs. number of rounds (Parve)
- Algebraic analysis: polynomial structure and key recovery (chain_and_sum)
- S-box characterization: Walsh-Hadamard nonlinearity, differential uniformity,
  fixed points, bijectivity, algebraic degree (XSM3 S-box)
- Key solver implementation (not in the repository): algebraic key recovery
  checked on fresh messages (chain_and_sum)
- Structural analysis: truncation width, birthday bounds (XOSC hashes)
- Tweak degeneration: zero-tweak search, fix_address verification (memory encryption)

Standard primitives (RSA, AES, SHA-1, HMAC, 3DES, RC4) were assessed against
published cryptanalysis literature, not retested — their properties are
well-established.

All test code is in the author's analysis suite, which is not in the repository.
