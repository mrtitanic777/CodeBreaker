#include "build/front/declarations.hpp"

namespace cb::build::front {

Declaration* Scope::find(Name name) const {
    const auto it = names_.find(name);
    return it == names_.end() ? nullptr : it->second;
}
Declaration* Scope::find_tag(Name name) const {
    const auto it = tags_.find(name);
    return it == tags_.end() ? nullptr : it->second;
}

void Scope::add(Declaration* declaration) {
    if (declaration->scope == nullptr) declaration->scope = this;
    if (declaration->name != nullptr) names_[declaration->name] = declaration;
    all_.push_back(declaration);
}
void Scope::add_tag(Declaration* declaration) {
    if (declaration->scope == nullptr) declaration->scope = this;
    if (declaration->name != nullptr) tags_[declaration->name] = declaration;
    all_.push_back(declaration);
}

}  // namespace cb::build::front
