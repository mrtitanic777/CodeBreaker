# Emulate

One emulator for every processor: `cb_cpu_create` makes a CPU from the processor's SLEIGH description (the exact build where there is
one), `cb_cpu_load` puts a program in its memory, `cb_cpu_step` and `cb_cpu_run` run it (to a stop address, a bad instruction or a
number of steps), `cb_cpu_registers`, `cb_cpu_reg_get`/`_set` and `cb_cpu_read` read the state back, and `cb_cpu_watch_writes` and
`cb_cpu_trace` are told of each write and each instruction. The tour runs a built-in Z80 program (the sum of 1 to 10) and a 6502 one (a
count down into memory). Plain C.

```
Emulate
Emulate --trace                          every instruction, disassembled by cb_disasm as it runs
Emulate z80 3E053D20FD76 0 0x5           any bytes for any described processor, at an address, to a stop address
```
