# src/formats/xbox/crypto

Xbox 360 crypto, keyvault, boot-chain and NAND tooling, ported to C++ from **Xbox-360-Crypto** by GoobyCorp,
under the **BSD 3-Clause License** (see LICENSE). Copyright and license are retained per its terms.

Ported from upstream's Python tools: XeCrypt (`xecrypt*`), MemCrypto (`mem_crypto*`), `bin2lang`, `build_lib`, `cpu_key`,
`exp_signer`, `format_key`, `harness`, `keystore`, `kv_tool`, the LZX wrapper (`lzx_dll`), `nand_tool`, the patch tools
(`patch_tools`), `sd_signer`, `se_patcher`, `shadowboot`, `xcp_dumper`, `xdk_extract`, `xekeys_signer`, `xell_unpack`,
`xkelib_exports`, `xsm3` and `xval`.

CodeBreaker's own, built on them: `bootchain`, `cpukey_ecd`, `custom_keys`, `flashplan`, `fuses`, `hypervisor`,
`keyvault`, `nand_dump`, `smc` and the `crypto` command (`tools.*`).

Not carried over: upstream's `bin/` folder (Microsoft's LZX libraries, the Free60 binutils, captured
request blobs -- point the `xbox360_crypto_bin` setting at a copy), `kv_checker.py` (needs those
blobs and checks a keyvault against Xbox LIVE), and `assembler.py` (needs keystone; CodeBreaker
has its own PowerPC tools).
