// BodyCalls: the function bodies a caller of BdCompileSource gives (CbBuild.h), as the compilers take them (build/x86cc/l2body.hpp).
#pragma once

#include "CbBuild.h"

#include "build/x86cc/l2body.hpp"

#include <string_view>

namespace Core {

class CallerBodies final : public cb::build::x86cc::BodySource {
public:
    explicit CallerBodies(const CbBodySource& source) : source_(source) {}
    bool gives(std::string_view function) const override;
    void build(std::string_view function, cb::build::x86cc::BodyBuilder& builder) override;

private:
    const CbBodySource& source_;
};

}  // namespace Core
