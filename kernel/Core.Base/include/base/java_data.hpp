// base/java_data.hpp -- where the data the Java transpiler ships with is found: the platform layer
// (platform/canonical, reference, companions, assets) and the API maps (api_maps/), all inside the lane's
// java folder. Machine locations (the XDK, Java, the decompiler jar, overlays) are settings, not here.
//
// A JavaData is made by whoever owns the conversion and handed down; nothing holds it globally.
#pragma once

#include <filesystem>
#include <initializer_list>
#include <memory>
#include <string_view>

namespace cb::java {

class JavaData {
public:
    explicit JavaData(std::filesystem::path root);

    // The folder of a checkout's Java lane: $CB_CHECKOUT_ROOT/data/java when the variable is set, else the
    // nearest config/java above the current directory, else the running CodeBreaker's. NotFoundError if none exists.
    static JavaData locate();

    // A folder on the disk: compilers are given what is in it (base/shipped.hpp unpacks a download's when this is first asked).
    const std::filesystem::path& root() const;

    // A data file or folder shipped with the lane: data.path({"platform", "canonical"}).
    std::filesystem::path path(std::initializer_list<std::string_view> parts) const;

private:
    struct Place;
    std::shared_ptr<Place> place_;
};

}  // namespace cb::java
