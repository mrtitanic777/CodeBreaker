# RGH / JTAG image building: design only

Status: **design, nothing implemented.** Building a bootable hacked image means taking a console's own flash (its keyvault and bootloaders,
unique per console and CPU key) and producing a new flash with patched loaders and a hacked kernel. This note says how CodeBreaker could do
that without shipping xeBuild or any Microsoft-derived file, and what must be decided first.

## What an image builder does

1. Reads a donor/console dump: the flash header, the SMC, the keyvault (kept as is, encrypted under the console's CPU key) and the loader chain.
2. Takes a retail kernel/hypervisor update (the XEX2/`xboxkrnl` patch set Microsoft released) and lays it into the flash file system.
3. Applies the exploit's loader patches (an RGH glitch-timed CB_B, a JTAG hypervisor patch) and fixes headers, hashes and signatures.
4. Writes spares and ECC (done: `add_spares`), maps bad blocks and the reserve area (reading done: `bad_blocks`), and verifies the result.

## Options

**A. Drive a user-supplied xeBuild (recommended first step).** CodeBreaker writes the configuration and file layout, runs the user's own
xeBuild executable and data folder through `core/process`, then re-reads the result with `health` and `identify` and refuses to write it unless
the checks pass. We ship no xeBuild, no kernels, no patches. Needs: a settings path (`xbox360_xebuild`), a typed options model (`flashplan` already
maps console + hack to image type and secure-boot block), and a clean-room description of xeBuild's command line (public usage, not its code).

**B. Our own builder.** Reimplements steps 2-3. The file-system and header work is ours to write from the spec. The patches are the problem:
the kernel update files are Microsoft's, and RGH/JTAG patch sets are third-party work. We could ship only *recipes* (offsets and byte
changes, with expected hashes) and apply them to files the user supplies; the user then provides every protected input and we ship none.

**C. Verify-only.** Never build; only check an image someone else built (`health`, plus bootchain consistency checks and a patch-recipe
comparison). Safest legally and still useful.

## Open questions

Legal: Is shipping byte-level patch recipes for Microsoft binaries acceptable, or only the user-supplied path? Do exploit patch sets carry their
authors' licences, and may they be described at all? Does a builder that signs images touch anti-circumvention law in the user's country?
Do we want it in the public repo, or only in the private Xbox 360 folder (see the Xbox 360 engine plan)?

Technical: Which CPU-key handling is needed (our `cpu_key` tools exist; the key is never printed or stored in logs)? How to prove a built image
without hardware (a boot simulator is out of reach; static checks only)? How are per-console keyvault fixes (region, DVD key) kept inside our
no-secrets rule? Which kernel versions and board types to support first? How is the build verified against a known-good public image?

Safety: A wrong image can brick a console; the writer must require an explicit confirm and a prior read-back of the original flash.

## Recommendation

Do C first (small, safe), then A behind a setting. Decide B only after the legal questions are answered by Logan.
