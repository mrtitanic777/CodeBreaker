# Core.KnowledgeBase

## Purpose

The knowledge base (`knowledge_base/knowledge_base.hpp`), a part of `Core.dll`: names, types and other facts by platform, kind and key, and the names of
bodies, in one SQLite file. It keeps a value as bytes and never looks inside. Writes take turns; a read that finds the first connection taken uses one of
its own, so readers do not wait for each other.

Programs reach it through the kernel's `Cm` functions (`CbKnowledge.h`); C++ code uses `knowledge/store.hpp` (Core.Knowledge), which calls them, makes
the values, and reads the files people write.

## Exports

None: it is linked into `Core.dll` only.

## Dependencies

Core.Database.lib, Runtime.lib
