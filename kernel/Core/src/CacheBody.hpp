// CacheBody: what a Cache object holds. The cache itself is shared with the threads using it.
#pragma once

#include "Object.hpp"

#include "cache/result_cache.hpp"

#include <memory>
#include <utility>

namespace Core {

struct CacheBody final : ObjectBody {
    explicit CacheBody(std::shared_ptr<cb::cache::ResultCache> opened) : cache(std::move(opened)) {}
    std::shared_ptr<cb::cache::ResultCache> cache;
};

}  // namespace Core
