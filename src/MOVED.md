# src/ has moved

As of 2026-12-17 this folder is retired: its code lives in the CodeBreakerV2 repository (GitHub/CodeBreakerV2), in the
components of its `Migration/Map.json` (core in `Kernel/Runtime/src/core`, decompile in `Subsystems/Decompiler/src/decompile`,
and so on). The copy there is CodeBreaker's src/ as of commit be0b3fbcf. Make every change there, not here: build with
`Migration\BuildMigrated.cmd build all` in CodeBreakerV2, tests are `build\msvc-migrated\Migrated\bin\Release\cb_tests.exe`.
