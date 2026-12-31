#include "base/java_data.hpp"

#include <mutex>
#include <string>
#include <utility>

#include "base/config.hpp"
#include "base/shipped.hpp"
#include "core/error.hpp"
#include "core/env.hpp"
#include "core/fs.hpp"

namespace cb::java {

namespace stdfs = std::filesystem;

JavaData JavaData::locate() {
    if (auto env = env::get("CB_CHECKOUT_ROOT"); env && !env->empty()) {
        stdfs::path root = fs::from_text(*env) / "config" / "java";
        if (fs::is_folder(root)) return JavaData(root);
    }
    std::error_code ec;
    stdfs::path dir = stdfs::current_path(ec);
    while (!ec && !dir.empty()) {
        stdfs::path candidate = dir / "config" / "java";
        if (fs::is_folder(candidate)) return JavaData(candidate);
        stdfs::path parent = dir.parent_path();
        if (parent == dir) break;
        dir = parent;
    }
    // (a download started from another folder: its own)
    if (const stdfs::path own = config::current().checkout_root() / "config" / "java"; fs::is_folder(own)) return JavaData(own);
    throw NotFoundError(stdfs::path("config/java"), 0, "the Java lane's data folder was not found");
}

struct JavaData::Place {
    std::once_flag once;
    stdfs::path root;
};

JavaData::JavaData(stdfs::path root) : place_(std::make_shared<Place>()) { place_->root = std::move(root); }

const stdfs::path& JavaData::root() const {
    std::call_once(place_->once, [this] { place_->root = shipped::on_disk(place_->root); });
    return place_->root;
}

stdfs::path JavaData::path(std::initializer_list<std::string_view> parts) const {
    stdfs::path out = root();
    for (std::string_view part : parts) out /= fs::from_text(part);
    return out;
}

}  // namespace cb::java
