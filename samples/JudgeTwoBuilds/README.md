# JudgeTwoBuilds

The original build of a program beside the one rebuilt from CodeBreaker's source: `cb_module_judge` decompiles every function, builds it
with the lane's toolchain and runs it beside the original in the emulator (the judge `codebreaker check` runs), and prints the module's
tally by `cb_verdict_class`; `cb_function_verdict` gives each function's verdict and the judge's reason. The verdicts are kept in the
state folder under the module's content, so a second run reads them. Plain C.

The win32 lane builds with OpenWatcom: set `CB_OPENWATCOM` to its folder (the gate uses the checkout's `toolchains\openwatcom\rel`).

```
set CB_OPENWATCOM=C:\WATCOM
JudgeTwoBuilds lz32.dll
JudgeTwoBuilds lz32.dll LZCopy
```
