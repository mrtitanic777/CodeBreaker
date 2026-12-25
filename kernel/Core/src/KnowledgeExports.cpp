// Core.dll's Cm functions (CbKnowledge.h). The object manager's lock is held only to find the base, and the base's own is let go before a
// routine is called.
#include "CbKnowledge.h"
#include "ExportGate.hpp"

#include <cstring>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace {

using cb::knowledge_base::Body;
using cb::knowledge_base::Change;
using cb::knowledge_base::KnowledgeBase;
using cb::knowledge_base::Piece;

// Runs `operation` on the base of a handle, with no lock held.
template <typename Operation>
CbStatus WithBase(CbHandle handle, Operation operation) {
    return Core::WithManager([&](Core::ObjectManager& manager) -> CbStatus {
        std::shared_ptr<KnowledgeBase> base;
        const CbStatus status = manager.FindKnowledge(handle, base);
        return CB_FAILED(status) ? status : operation(*base);
    });
}

std::string_view TextOr(const char* text) { return text == nullptr ? std::string_view() : std::string_view(text); }

std::optional<std::string> OptionalText(const char* text) {
    return text == nullptr ? std::nullopt : std::optional<std::string>(text);
}

const char* PointerOf(const std::optional<std::string>& text) { return text ? text->c_str() : nullptr; }

void Tell(const Piece& piece, CbKnowledgeValueRoutine routine, void* context) {
    CbKnowledgeValue told{};
    told.size = sizeof told;
    told.platform = piece.platform.c_str();
    told.kind = piece.kind.c_str();
    told.key = piece.key.c_str();
    if (piece.value) {
        told.value = piece.value->empty() ? static_cast<const void*>("") : piece.value->data();
        told.valueSize = piece.value->size();
    }
    told.digest = piece.digest.c_str();
    told.source = piece.source.c_str();
    told.origin = piece.origin.c_str();
    told.made = piece.made;
    routine(context, &told);
}

void Tell(const Body& body, CbBodyRoutine routine, void* context) {
    CbBodyInfo told{};
    told.size = sizeof told;
    told.address = body.address.c_str();
    told.digest = body.digest.c_str();
    told.name = PointerOf(body.name);
    told.source = PointerOf(body.source);
    routine(context, &told);
}

CbStatus Tell(const std::optional<std::string>& text, CbTextRoutine routine, void* context) {
    if (!text) {
        return CB_STATUS_NOT_FOUND;
    }
    routine(context, text->c_str());
    return CB_STATUS_SUCCESS;
}

// The changes a caller's values say; false when one is not whole. `named`: each says its own platform and kind.
bool ReadChanges(const CbKnowledgeValue* values, size_t count, bool named, std::vector<Change>& changes) {
    if (values == nullptr && count != 0) {
        return false;
    }
    changes.reserve(count);
    for (size_t i = 0; i < count; ++i) {
        const CbKnowledgeValue& value = values[i];
        const bool remove = (value.flags & CB_KNOWLEDGE_REMOVE) != 0;
        if (value.size != sizeof(CbKnowledgeValue) || (value.flags & ~CB_KNOWLEDGE_REMOVE) != 0 || value.key == nullptr ||
            (named && (value.platform == nullptr || value.kind == nullptr)) || (remove && !named) ||
            (!remove && (value.value == nullptr || value.digest == nullptr || value.origin == nullptr))) {
            return false;
        }
        changes.push_back({TextOr(value.platform), TextOr(value.kind), value.key,
                           {static_cast<const std::uint8_t*>(value.value), value.valueSize}, TextOr(value.digest),
                           TextOr(value.source), TextOr(value.origin), remove});
    }
    return true;
}

// The bodies a caller's list says; false when one is not whole.
bool ReadBodies(const CbBodyInfo* bodies, size_t count, bool places, std::vector<Body>& read) {
    if (bodies == nullptr && count != 0) {
        return false;
    }
    read.reserve(count);
    for (size_t i = 0; i < count; ++i) {
        const CbBodyInfo& body = bodies[i];
        if (body.size != sizeof(CbBodyInfo) || body.digest == nullptr || (places ? body.address : body.name) == nullptr) {
            return false;
        }
        read.push_back({std::string(TextOr(body.address)), body.digest, OptionalText(body.name), OptionalText(body.source)});
    }
    return true;
}

}  // namespace

extern "C" CbStatus CB_CALL CmOpenBase(const CbKnowledgeRequest* request, CbHandle* base) {
    if (request == nullptr || request->size != sizeof(CbKnowledgeRequest) || request->name == nullptr ||
        request->file == nullptr || base == nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    return Core::WithManager([&](Core::ObjectManager& manager) {
        const std::filesystem::path file(std::u8string(request->file, request->file + std::strlen(request->file)));
        return manager.OpenKnowledge(request->name, std::make_shared<KnowledgeBase>(file), request->objectFlags, *base);
    });
}

extern "C" CbStatus CB_CALL CmReadValue(CbHandle base, const char* platform, const char* kind, const char* key,
                                        CbKnowledgeValueRoutine routine, void* context) {
    if (platform == nullptr || kind == nullptr || key == nullptr || routine == nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    return WithBase(base, [&](KnowledgeBase& opened) {
        const auto piece = opened.read(platform, kind, key);
        if (!piece) {
            return CB_STATUS_NOT_FOUND;
        }
        Tell(*piece, routine, context);
        return CB_STATUS_SUCCESS;
    });
}

extern "C" CbStatus CB_CALL CmEnumerateValues(CbHandle base, const char* platform, const char* kind, const char* origin,
                                              CbKnowledgeValueRoutine routine, void* context) {
    if ((platform == nullptr) != (kind == nullptr) || routine == nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    return WithBase(base, [&](KnowledgeBase& opened) {
        for (const Piece& piece : opened.pieces(TextOr(platform), TextOr(kind), TextOr(origin))) {
            Tell(piece, routine, context);
        }
        return CB_STATUS_SUCCESS;
    });
}

extern "C" CbStatus CB_CALL CmWriteValues(CbHandle base, const CbKnowledgeValue* values, size_t count) {
    return WithBase(base, [&](KnowledgeBase& opened) {
        std::vector<Change> changes;
        if (!ReadChanges(values, count, true, changes)) {
            return CB_STATUS_INVALID_PARAMETER;
        }
        opened.write(changes);
        return CB_STATUS_SUCCESS;
    });
}

extern "C" CbStatus CB_CALL CmReplaceKind(CbHandle base, const char* platform, const char* kind, const char* stamp,
                                          const char* source, const CbKnowledgeValue* values, size_t count) {
    if (platform == nullptr || kind == nullptr || stamp == nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    return WithBase(base, [&](KnowledgeBase& opened) {
        std::vector<Change> changes;
        if (!ReadChanges(values, count, false, changes)) {
            return CB_STATUS_INVALID_PARAMETER;
        }
        opened.replace_kind(platform, kind, stamp, TextOr(source), changes);
        return CB_STATUS_SUCCESS;
    });
}

extern "C" CbStatus CB_CALL CmQueryStamp(CbHandle base, const char* platform, const char* kind, CbTextRoutine routine,
                                         void* context) {
    if (platform == nullptr || kind == nullptr || routine == nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    return WithBase(base, [&](KnowledgeBase& opened) { return Tell(opened.stamp(platform, kind), routine, context); });
}

extern "C" CbStatus CB_CALL CmSetStamp(CbHandle base, const char* platform, const char* kind, const char* stamp,
                                       const char* source) {
    if (platform == nullptr || kind == nullptr || stamp == nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    return WithBase(base, [&](KnowledgeBase& opened) {
        opened.set_stamp(platform, kind, stamp, TextOr(source));
        return CB_STATUS_SUCCESS;
    });
}

extern "C" CbStatus CB_CALL CmQueryDigest(CbHandle base, const char* platform, const char* kind, const char* key,
                                          CbTextRoutine routine, void* context) {
    if (platform == nullptr || kind == nullptr || routine == nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    return WithBase(base, [&](KnowledgeBase& opened) {
        const auto one = key == nullptr ? std::nullopt : std::optional<std::string_view>(key);
        return Tell(opened.digest(platform, kind, one), routine, context);
    });
}

extern "C" CbStatus CB_CALL CmEnumerateKinds(CbHandle base, const char* platform, CbKnowledgeKindRoutine routine,
                                             void* context) {
    if (routine == nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    return WithBase(base, [&](KnowledgeBase& opened) {
        for (const auto& kind : opened.kinds(TextOr(platform))) {
            const CbKnowledgeKindInfo told{sizeof told,         kind.platform.c_str(), kind.kind.c_str(), kind.origin.c_str(),
                                           kind.source.c_str(), kind.keys,             kind.bytes};
            routine(context, &told);
        }
        return CB_STATUS_SUCCESS;
    });
}

extern "C" CbStatus CB_CALL CmQueryMark(CbHandle base, const char* what, CbTextRoutine routine, void* context) {
    if (what == nullptr || routine == nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    return WithBase(base, [&](KnowledgeBase& opened) { return Tell(opened.mark(what), routine, context); });
}

extern "C" CbStatus CB_CALL CmSetMark(CbHandle base, const char* what, const char* mark) {
    if (what == nullptr || mark == nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    return WithBase(base, [&](KnowledgeBase& opened) {
        opened.set_mark(what, mark);
        return CB_STATUS_SUCCESS;
    });
}

extern "C" CbStatus CB_CALL CmRegisterModule(CbHandle base, const char* module, const char* name, const char* platform) {
    if (module == nullptr || name == nullptr || platform == nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    return WithBase(base, [&](KnowledgeBase& opened) {
        opened.add_module(module, name, platform);
        return CB_STATUS_SUCCESS;
    });
}

extern "C" CbStatus CB_CALL CmSetBodies(CbHandle base, const char* module, const CbBodyInfo* bodies, size_t count) {
    if (module == nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    return WithBase(base, [&](KnowledgeBase& opened) {
        std::vector<Body> read;
        if (!ReadBodies(bodies, count, true, read)) {
            return CB_STATUS_INVALID_PARAMETER;
        }
        opened.set_bodies(module, read);
        return CB_STATUS_SUCCESS;
    });
}

extern "C" CbStatus CB_CALL CmEnumerateBodies(CbHandle base, const char* module, CbBodyRoutine routine, void* context) {
    if (module == nullptr || routine == nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    return WithBase(base, [&](KnowledgeBase& opened) {
        for (const Body& body : opened.bodies(module)) {
            Tell(body, routine, context);
        }
        return CB_STATUS_SUCCESS;
    });
}

extern "C" CbStatus CB_CALL CmNameBodies(CbHandle base, const CbBodyInfo* names, size_t count) {
    return WithBase(base, [&](KnowledgeBase& opened) {
        std::vector<Body> read;
        if (!ReadBodies(names, count, false, read)) {
            return CB_STATUS_INVALID_PARAMETER;
        }
        opened.name_bodies(read);
        return CB_STATUS_SUCCESS;
    });
}

extern "C" CbStatus CB_CALL CmQueryBodyName(CbHandle base, const char* digest, CbBodyRoutine routine, void* context) {
    if (digest == nullptr || routine == nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    return WithBase(base, [&](KnowledgeBase& opened) {
        const auto body = opened.body_name(digest);
        if (!body) {
            return CB_STATUS_NOT_FOUND;
        }
        Tell(*body, routine, context);
        return CB_STATUS_SUCCESS;
    });
}

extern "C" CbStatus CB_CALL CmEnumerateBodyNames(CbHandle base, const char* module, CbBodyRoutine routine, void* context) {
    if (routine == nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    return WithBase(base, [&](KnowledgeBase& opened) {
        for (const Body& body : module == nullptr ? opened.given_names() : opened.names_of_module(module)) {
            Tell(body, routine, context);
        }
        return CB_STATUS_SUCCESS;
    });
}

extern "C" CbStatus CB_CALL CmQueryBodyCounts(CbHandle base, const char* digest, CbBodyCounts* counts) {
    if (counts == nullptr || counts->size != sizeof(CbBodyCounts)) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    return WithBase(base, [&](KnowledgeBase& opened) {
        CbBodyCounts found{};
        found.size = sizeof found;
        if (digest != nullptr) {
            found.modules = opened.modules_with_body(digest);
        } else {
            const auto all = opened.body_counts();
            found.recorded = all.recorded;
            found.distinct = all.distinct;
            found.inSeveralModules = all.in_several_modules;
            found.copies = all.copies;
        }
        *counts = found;
        return CB_STATUS_SUCCESS;
    });
}
