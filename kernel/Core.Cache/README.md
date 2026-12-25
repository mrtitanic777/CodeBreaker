# Core.Cache

## Purpose

The cache of results (`cache/result_cache.hpp`), a part of `Core.dll`. A result is kept under a hash of everything it was made from. Every kind of
result has its own file and its own lock, so threads that use different kinds never wait for each other. The files are held under a limit: the results
used longest ago go first.

Programs reach it through the kernel's `Cc` functions (`CbCache.h`); C++ code uses `base/cache.hpp` (Core.Base), which calls them and makes the keys.

## Exports

None: it is linked into `Core.dll` only.

## Dependencies

Core.Database.lib, Runtime.lib
