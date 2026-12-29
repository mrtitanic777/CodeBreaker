// Core.dll's Cc functions (CbCache.h). The object manager's lock is held only to find the cache, never while a file is read.
#include "CbCache.h"
#include "ExportGate.hpp"

#include <cstring>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace {

using cb::cache::ResultCache;

std::filesystem::path PathFrom(const char* text) {
    return std::filesystem::path(std::u8string(text, text + std::strlen(text)));
}

// Runs `operation` on the cache of a handle, with no lock held.
template <typename Operation>
CbStatus WithCache(CbHandle handle, Operation operation) {
    return Core::WithManager([&](Core::ObjectManager& manager) -> CbStatus {
        std::shared_ptr<ResultCache> cache;
        const CbStatus status = manager.FindCache(handle, cache);
        return CB_FAILED(status) ? status : operation(*cache);
    });
}

CbCacheKindInfo InfoOf(const std::string& name, std::uint32_t flags = 0) {
    CbCacheKindInfo info{};
    info.size = sizeof info;
    info.flags = flags;
    info.name = name.c_str();
    return info;
}

}  // namespace

extern "C" CbStatus CB_CALL CcOpenCache(const CbCacheRequest* request, CbHandle* cache) {
    if (request == nullptr || request->size != sizeof(CbCacheRequest) || request->name == nullptr ||
        request->stateFolder == nullptr || request->sharedFolder == nullptr || cache == nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    return Core::WithManager([&](Core::ObjectManager& manager) {
        cb::cache::Config config;
        config.state_dir = PathFrom(request->stateFolder);
        config.shared_dir = PathFrom(request->sharedFolder);
        config.max_bytes = request->stateLimit;
        config.shared_max_bytes = request->sharedLimit;
        return manager.OpenCache(request->name, std::make_shared<ResultCache>(std::move(config)), request->objectFlags, *cache);
    });
}

extern "C" CbStatus CB_CALL CcDeclareKind(CbHandle cache, const char* kind, uint32_t flags, const char* generation) {
    if (kind == nullptr || generation == nullptr || (flags & ~CB_CACHE_KIND_SHARED) != 0) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    return WithCache(cache, [&](ResultCache& opened) {
        const auto scope = (flags & CB_CACHE_KIND_SHARED) != 0 ? cb::cache::Scope::Shared : cb::cache::Scope::State;
        opened.declare_kind(kind, {.scope = scope, .generation = generation});
        return CB_STATUS_SUCCESS;
    });
}

extern "C" CbStatus CB_CALL CcReadResult(CbHandle cache, const char* kind, const char* key, uint32_t schema,
                                         CbCacheResultRoutine routine, void* context) {
    if (kind == nullptr || key == nullptr || routine == nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    return WithCache(cache, [&](ResultCache& opened) {
        const auto result = opened.get(kind, key, schema);
        if (!result) {
            return CB_STATUS_NOT_FOUND;
        }
        routine(context, result->data(), result->size());
        return CB_STATUS_SUCCESS;
    });
}

extern "C" CbStatus CB_CALL CcWriteResult(CbHandle cache, const char* kind, const char* key, uint32_t schema,
                                          const void* data, size_t size) {
    if (kind == nullptr || key == nullptr || (data == nullptr && size != 0)) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    return WithCache(cache, [&](ResultCache& opened) {
        opened.put(kind, key, {static_cast<const std::uint8_t*>(data), size}, schema);
        return CB_STATUS_SUCCESS;
    });
}

extern "C" CbStatus CB_CALL CcBeginWrites(CbHandle cache, const char* kind) {
    if (kind == nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    return WithCache(cache, [&](ResultCache& opened) {
        opened.begin_writes(kind);
        return CB_STATUS_SUCCESS;
    });
}

extern "C" CbStatus CB_CALL CcEndWrites(CbHandle cache, const char* kind) {
    if (kind == nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    return WithCache(cache, [&](ResultCache& opened) {
        opened.end_writes(kind);
        return CB_STATUS_SUCCESS;
    });
}

extern "C" CbStatus CB_CALL CcQueryResultPath(CbHandle cache, const char* kind, const char* key, char* path, size_t capacity,
                                              size_t* required) {
    if (kind == nullptr || key == nullptr || required == nullptr || (path == nullptr && capacity != 0)) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    return WithCache(cache, [&](ResultCache& opened) {
        const std::u8string text = opened.path(kind, key).u8string();
        *required = text.size() + 1;
        if (capacity < *required) {
            return CB_STATUS_BUFFER_TOO_SMALL;
        }
        std::memcpy(path, text.c_str(), *required);
        return CB_STATUS_SUCCESS;
    });
}

extern "C" CbStatus CB_CALL CcHoldLimit(CbHandle cache, uint64_t stateLimit, uint64_t* freed) {
    return WithCache(cache, [&](ResultCache& opened) {
        const std::uint64_t bytes = stateLimit == CB_CACHE_OWN_LIMIT ? opened.hold() : opened.hold(stateLimit);
        if (freed != nullptr) {
            *freed = bytes;
        }
        return CB_STATUS_SUCCESS;
    });
}

extern "C" CbStatus CB_CALL CcEnumerateKinds(CbHandle cache, CbCacheKindRoutine routine, void* context) {
    if (routine == nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    return WithCache(cache, [&](ResultCache& opened) {
        for (const cb::cache::KindStats& kind : opened.stats()) {
            std::vector<CbCacheGeneration> generations;
            for (std::size_t i = 0; i < kind.generations.size(); ++i) {
                generations.push_back({kind.generations[i].c_str(), kind.of_now[i] ? 1u : 0u});
            }
            CbCacheKindInfo info = InfoOf(kind.kind, kind.scope == cb::cache::Scope::Shared ? CB_CACHE_KIND_SHARED : 0);
            info.bytes = kind.bytes;
            info.resultCount = kind.results;
            info.current = kind.current ? kind.current->c_str() : nullptr;
            info.generations = generations.data();
            info.generationCount = generations.size();
            routine(context, &info);
        }
        return CB_STATUS_SUCCESS;
    });
}

extern "C" CbStatus CB_CALL CcEnumerateLookups(CbHandle cache, CbCacheKindRoutine routine, void* context) {
    if (routine == nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    return WithCache(cache, [&](ResultCache& opened) {
        for (const auto& [name, count] : opened.counts()) {
            CbCacheKindInfo info = InfoOf(name);
            info.foundCount = count.found;
            info.missedCount = count.missed;
            routine(context, &info);
        }
        return CB_STATUS_SUCCESS;
    });
}

extern "C" CbStatus CB_CALL CcPruneCache(CbHandle cache, CbCacheKindRoutine routine, void* context) {
    if (routine == nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    return WithCache(cache, [&](ResultCache& opened) {
        for (const cb::cache::Dropped& dropped : opened.prune()) {
            std::vector<CbCacheGeneration> generations;
            for (const std::string& name : dropped.generations) {
                generations.push_back({name.c_str(), 0});
            }
            CbCacheKindInfo info = InfoOf(dropped.kind);
            info.generations = generations.data();
            info.generationCount = generations.size();
            routine(context, &info);
        }
        return CB_STATUS_SUCCESS;
    });
}

extern "C" CbStatus CB_CALL CcClearCache(CbHandle cache, uint64_t* freed) {
    return WithCache(cache, [&](ResultCache& opened) {
        const std::uint64_t bytes = opened.clear();
        if (freed != nullptr) {
            *freed = bytes;
        }
        return CB_STATUS_SUCCESS;
    });
}

extern "C" CbStatus CB_CALL CcCloseFiles(CbHandle cache) {
    return WithCache(cache, [](ResultCache& opened) {
        opened.close();
        return CB_STATUS_SUCCESS;
    });
}
