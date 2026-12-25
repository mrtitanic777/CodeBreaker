// KnowledgeBody: what a Knowledge object holds. The base itself is shared with the threads using it.
#pragma once

#include "Object.hpp"

#include "knowledge_base/knowledge_base.hpp"

#include <memory>
#include <utility>

namespace Core {

struct KnowledgeBody final : ObjectBody {
    explicit KnowledgeBody(std::shared_ptr<cb::knowledge_base::KnowledgeBase> opened) : base(std::move(opened)) {}
    std::shared_ptr<cb::knowledge_base::KnowledgeBase> base;
};

}  // namespace Core
