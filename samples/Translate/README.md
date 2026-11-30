# Translate

A source file translated into another language through L2 and proved: `cb_file_translate` runs the front end, writes the back end's
program, builds it, runs it beside the original and compares them; the files are written into the out folder only when the verdict is
`CB_TRANSLATION_AGREES`. `primes.py` (beside this file) is the program the gate translates: Python to C++17, proved by running its
`run_*` functions in CPython and in the C++. `--list` prints `cb_language_list` and `cb_translate_path_list`. Plain C.

```
Translate primes.py cpp17 out           needs Python and a C++17 compiler (Visual Studio's cl, g++ or clang++)
Translate --list
```
