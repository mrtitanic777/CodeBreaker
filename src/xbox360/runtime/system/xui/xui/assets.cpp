#include "xui/assets.h"

#include "log.h"

#include <algorithm>
#include <cctype>
#include <format>
#include <functional>
#include <tuple>

namespace xui
{
    bool Assets::Load(const std::filesystem::path& dir, std::string& error)
    {
        const std::vector<std::filesystem::path> files = ListFiles(dir);
        for (const std::filesystem::path& p : files)
        {
            if (p.extension() == ".xzp")
            {
                Package package;
                std::string why;
                if (!package.Load(p, why))
                {
                    error = std::format("{}: {}", p.filename().string(), why);
                    return false;
                }
                basePackages_.insert(p.stem().string());
                packages_.emplace(p.stem().string(), std::move(package));
            }
            else if (p.extension() == ".xtt")
            {
                std::vector<uint8_t> data;
                auto font = std::make_unique<Font>();
                std::string why;
                if (!ReadFile(p, data) || !font->Load(std::move(data), why))
                {
                    error = std::format("{}: {}", p.filename().string(), why);
                    return false;
                }
                const std::string name = font->Name();
                std::string file = p.filename().string();
                std::transform(file.begin(), file.end(), file.begin(), [](unsigned char c) { return char(std::tolower(c)); });
                fontFiles_[file] = name;
                if (!fonts_.emplace(name, std::move(font)).second)
                    Log("System UI: font {} ({}) not loaded: a font of that name is", name, p.filename().string());
            }
        }
        if (files.empty())
        {
            error = std::format("cannot list {}", dir.string());
            return false;
        }
        if (!fonts_.contains("Xbox TC"))
        {
            error = "the system font xenonclatin.xtt (Xbox TC) is missing";
            return false;
        }
        return LoadSkin(error);
    }

    bool Assets::ReplaceFont(const std::filesystem::path& file, std::string& error)
    {
        std::vector<uint8_t> data;
        auto font = std::make_unique<Font>();
        std::string why;
        if (!ReadFile(file, data) || !font->Load(std::move(data), why))
        {
            error = std::format("{}: {}", file.filename().string(), why.empty() ? std::string("cannot be read") : why);
            return false;
        }
        const std::string name = font->Name();
        fonts_[name] = std::move(font);
        return true;
    }

    bool Assets::RegisterTypeface(std::string name, std::string_view file, std::string fallback)
    {
        if (const size_t slash = file.find_last_of("/\\:"); slash != std::string_view::npos)
            file = file.substr(slash + 1);
        std::string key(file);
        std::transform(key.begin(), key.end(), key.begin(), [](unsigned char c) { return char(std::tolower(c)); });
        const auto it = fontFiles_.find(key);
        if (it == fontFiles_.end() || !fonts_.contains(it->second))
            return false;
        typefaces_[std::move(name)] = Typeface{ it->second, std::move(fallback) };
        return true;
    }

    Font& Assets::TypefaceFont(std::string_view typeface)
    {
        if (!typeface.empty())
            if (const auto t = typefaces_.find(typeface); t != typefaces_.end())
                if (const auto f = fonts_.find(t->second.font); f != fonts_.end())
                    return *f->second;
        return DefaultFont();
    }

    Font& Assets::FontFor(std::string_view typeface, char32_t c)
    {
        for (int guard = 0; guard < 4 && !typeface.empty(); guard++)
        {
            const auto t = typefaces_.find(typeface);
            if (t == typefaces_.end())
                break;
            if (const auto f = fonts_.find(t->second.font); f != fonts_.end() && f->second->GlyphIndex(c) != 0)
                return *f->second;
            typeface = t->second.fallback;
        }
        return FontFor(c);
    }

    Font& Assets::FontFor(char32_t c)
    {
        Font& main = DefaultFont();
        if (c < 0x80 || main.GlyphIndex(c) != 0)
            return main;
        for (auto& [name, font] : fonts_)
            if (font.get() != &main && font->GlyphIndex(c) != 0)
                return *font;
        static bool logged = false;
        if (!logged)
        {
            logged = true;
            std::string names;
            for (auto& [name, font] : fonts_)
                names += std::format(" [{}]", name);
            Log("System UI: no font has U+{:04X} (fonts:{})", uint32_t(c), names);
        }
        return main;
    }

    bool Assets::LoadSkin(std::string& error)
    {
        const Package* skin = FindPackage("huduiskin.skin");
        const Package::Entry* entry = skin ? skin->Find("skin.xur") : nullptr;
        auto scene = std::make_unique<Scene>();
        std::string why;
        if (!entry || !FindPackage(kSkinBase) || !scene->Load(entry->data, entry->size, why))
        {
            error = entry ? "skin.xur: " + why : "huduiskin.skin.xzp / xam.skin.xzp (the HUD skin) are missing";
            return false;
        }
        std::map<std::string, const Node*, std::less<>> visuals;
        std::function<void(const Node&)> index = [&](const Node& node) {
            if (node.className == "XuiVisual")
            {
                const std::string id = node.Id();
                if (!id.empty() && !visuals.contains(id))
                    visuals.emplace(id, &node);
            }
            for (const Node& child : node.children)
                index(child);
        };
        index(scene->Root());
        // An older system update's skin (ReplacePackages) lacks visuals the newer scenes still shown over it name (17559's
        // Guide.Friends lists over 1888's skin: List_Fullwidth_icon_string_x3): those stay the replaced skin's.
        for (const auto& [id, node] : visuals_)
            if (!visuals.contains(id))
                skinFallback_.try_emplace(id, node, skin_.get());
        std::erase_if(skinFallback_, [&](const auto& e) { return visuals.contains(e.first); });
        if (!baseSkin_ && !visuals_.empty())
        {
            baseSkin_ = skin_.get();
            baseVisuals_ = visuals_;
        }
        retiredScenes_.push_back(std::move(skin_));
        skin_ = std::move(scene);
        visuals_ = std::move(visuals);
        return true;
    }

    bool Assets::ReplacePackages(const std::filesystem::path& dir, std::string& error)
    {
        bool skin = false;
        const std::vector<std::filesystem::path> files = ListFiles(dir);
        for (const std::filesystem::path& p : files)
        {
            if (p.extension() != ".xzp")
                continue;
            Package package;
            std::string why;
            if (!package.Load(p, why))
            {
                error = std::format("{}: {}", p.string(), why);
                return false;
            }
            const std::string name = p.stem().string();
            skin |= name == "huduiskin.skin";
            basePackages_.erase(name);
            if (auto it = packages_.find(name); it != packages_.end())
            {
                // The base folder's stays findable as "base:<name>": the runtime's string indices are its tables'.
                if (!packages_.contains(kBasePrefix + name))
                    packages_.emplace(kBasePrefix + name, std::move(it->second));
                else
                    retiredPackages_.push_back(std::move(it->second));
                packages_.erase(it);
            }
            packages_.emplace(name, std::move(package));
            // Its scenes and string tables are loaded again from the new one.
            const std::string prefix = name + "/";
            for (auto it = scenes_.begin(); it != scenes_.end();)
                if (it->first.starts_with(prefix))
                {
                    retiredScenes_.push_back(std::move(it->second));
                    it = scenes_.erase(it);
                }
                else
                    ++it;
            std::erase_if(strings_, [&](const auto& e) { return e.first.starts_with(prefix); });
        }
        if (files.empty())
        {
            error = std::format("cannot list {}", dir.string());
            return false;
        }
        // Images: a locator may name any package (sharedres://), so all are decoded again.
        {
            std::lock_guard lock(imagesMutex_);
            for (auto& [key, image] : images_)
                retiredImages_.push_back(std::move(image));
            images_.clear();
        }
        return !skin || LoadSkin(error);
    }

    bool Assets::AddPackage(std::string name, std::vector<uint8_t> data, std::string& error, bool version8Control)
    {
        Package package;
        if (!package.Load(std::move(data), error))
            return false;
        package.version8Control = version8Control;
        packages_.insert_or_assign(std::move(name), std::move(package));
        return true;
    }

    const Package* Assets::FindPackage(std::string_view name) const
    {
        const auto it = packages_.find(name);
        if (it != packages_.end())
            return &it->second;
        return fallbackPackages_ ? fallbackPackages_->FindPackage(name) : nullptr;
    }

    const Scene* Assets::LoadSceneAt(std::string_view path, std::string_view basePackage, std::string* package)
    {
        std::string packageName, entryName;
        if (!Locate(path, basePackage, packageName, entryName))
            return nullptr;
        if (package)
            *package = packageName;
        return LoadScene(packageName, entryName);
    }

    const Scene* Assets::LoadScene(std::string_view package, std::string_view entry)
    {
        const std::string key = std::string(package) + "/" + std::string(entry);
        if (const auto it = scenes_.find(key); it != scenes_.end())
            return it->second.get();
        std::unique_ptr<Scene> scene;
        const Package* p = FindPackage(package);
        const Package::Entry* e = p ? p->Find(entry) : nullptr;
        std::string error;
        if (!e)
            Log("System UI: scene {} is missing", key);
        else if (scene = std::make_unique<Scene>(); !scene->Load(e->data, e->size, error, p->version8Control))
        {
            Log("System UI: scene {}: {}", key, error);
            scene.reset();
        }
        return scenes_.emplace(key, std::move(scene)).first->second.get();
    }

    const std::vector<std::string>* Assets::Strings(std::string_view package, std::string_view entry)
    {
        const std::string key = std::string(package) + "/" + std::string(entry);
        if (const auto it = strings_.find(key); it != strings_.end())
            return &it->second;
        const Package* p = FindPackage(package);
        const Package::Entry* e = p ? p->Find(entry) : nullptr;
        std::vector<std::string> table;
        std::string error;
        if (!e || !ReadStringTable(e->data, e->size, table, error))
        {
            Log("System UI: string table {} {}", key, e ? error : std::string("is missing"));
            return nullptr;
        }
        return &strings_.emplace(key, std::move(table)).first->second;
    }

    const Assets::PackageSkin* Assets::PackageSkinOf(std::string_view package) const
    {
        // Not the skin packages themselves (huduiskin.skin, xam.skin: XAM's skin, found the usual way).
        // Guide modules only: a dashboard's packages hold a skin.xur too (its theme, SetThemeSkins), which must not come
        // before the skins set for them.
        if (!package.starts_with("guide.") || package == kSkinBase || package.ends_with(".skin"))
            return nullptr;
        if (const auto it = ownSkins_.find(package); it != ownSkins_.end())
            return it->second.scene ? &it->second : nullptr;
        PackageSkin& skin = ownSkins_[std::string(package)];
        const Package* p = FindPackage(package);
        if (p && p->Find("Skin.xur"))
            skin.scene = const_cast<Assets*>(this)->LoadScene(package, "Skin.xur");
        if (!skin.scene)
            return nullptr;
        std::function<void(const Node&)> index = [&](const Node& node) {
            if (node.className == "XuiVisual" && !node.Id().empty())
                skin.visuals.try_emplace(node.Id(), &node);
            for (const Node& child : node.children)
                index(child);
        };
        index(skin.scene->Root());
        Log("System UI: {}'s own skin: {} visuals", package, skin.visuals.size());
        return &skin;
    }

    bool Assets::FindVisual(std::string_view name, const Node*& node, const Scene*& scene, std::string& base,
                            const Scene* from, std::string_view fromPackage) const
    {
        if (const auto it = prefixedVisuals_.find(name); it != prefixedVisuals_.end())
        {
            node = it->second.node;
            scene = it->second.scene;
            base = it->second.base;
            return true;
        }
        bool ownSkin = false;
        for (const auto& [prefix, visuals] : packageSkins_)
            if (fromPackage.starts_with(prefix))
            {
                ownSkin = true;
                if (const auto it = visuals.find(name); it != visuals.end())
                {
                    node = it->second.node;
                    scene = it->second.scene;
                    base = it->second.base;
                    return true;
                }
            }
        if (!ownSkin)
            if (const PackageSkin* own = PackageSkinOf(fromPackage))
                if (const auto it = own->visuals.find(name); it != own->visuals.end())
                {
                    node = it->second;
                    scene = own->scene;
                    base = std::string(fromPackage);
                    return true;
                }
        if (!ownSkin)
            if (const auto it = themeVisuals_.find(name); it != themeVisuals_.end())
            {
                node = it->second.node;
                scene = it->second.scene;
                base = it->second.base;
                return true;
            }
        base = kSkinBase;
        if (baseSkin_ && (from == baseSkin_ || (fromPackage != kSkinBase && basePackages_.contains(fromPackage))))
            if (const auto it = baseVisuals_.find(name); it != baseVisuals_.end())
            {
                node = it->second;
                scene = baseSkin_;
                return true;
            }
        node = Visual(name);
        scene = skin_.get();
        if (!node)
            if (const auto it = skinFallback_.find(name); it != skinFallback_.end())
                std::tie(node, scene) = it->second;
        return node != nullptr;
    }

    bool Assets::SetPackageSkin(const std::string& packagePrefix, const std::string& package, const std::string& entry,
                                const std::string& imageBase)
    {
        const Scene* scene = FindPackage(package) ? LoadScene(package, entry) : nullptr;
        if (!scene)
            return false;
        std::map<std::string, ThemeVisual, std::less<>> visuals;
        std::function<void(const Node&)> index = [&](const Node& node) {
            if (node.className == "XuiVisual" && !node.Id().empty())
                visuals.try_emplace(node.Id(), ThemeVisual{ &node, scene, imageBase.empty() ? package : imageBase });
            for (const Node& child : node.children)
                index(child);
        };
        index(scene->Root());
        std::erase_if(packageSkins_, [&](const auto& p) { return p.first == packagePrefix; });
        packageSkins_.emplace_back(packagePrefix, std::move(visuals));
        return true;
    }

    bool Assets::SetThemeSkins(const std::vector<std::pair<std::string, std::string>>& skins, std::string& error)
    {
        themeVisuals_.clear();
        for (const auto& [package, entry] : skins)
        {
            if (!FindPackage(package))
                continue; // a skin package this version does not have
            const Scene* scene = LoadScene(package, entry);
            if (!scene)
            {
                error = std::format("theme skin {}/{} is missing or unreadable (log)", package, entry);
                themeVisuals_.clear();
                return false;
            }
            std::function<void(const Node&)> index = [&](const Node& node) {
                if (node.className == "XuiVisual" && !node.Id().empty())
                    themeVisuals_.try_emplace(node.Id(), ThemeVisual{ &node, scene, package });
                for (const Node& child : node.children)
                    index(child);
            };
            index(scene->Root());
        }
        return true;
    }

    bool Assets::LoadPrefixedVisuals(std::string_view package, std::string_view entry, std::string_view prefix)
    {
        const Scene* scene = LoadScene(package, entry);
        if (!scene)
            return false;
        // As XuiLoadVisualFromBinary: every XuiVisual with an Id, nested ones included, under prefix + Id; paths
        // inside stay relative to the skin's own package (XuiVisualSetBasePath).
        std::function<void(const Node&)> index = [&](const Node& node) {
            if (node.className == "XuiVisual" && !node.Id().empty())
                prefixedVisuals_.insert_or_assign(std::string(prefix) + node.Id(),
                                                  ThemeVisual{ &node, scene, std::string(package) });
            for (const Node& child : node.children)
                index(child);
        };
        index(scene->Root());
        visualPrefixes_.emplace(prefix);
        return true;
    }

    void Assets::FreePrefixedVisuals(std::string_view prefix)
    {
        std::erase_if(prefixedVisuals_, [&](const auto& e) { return e.first.starts_with(prefix); });
        if (const auto it = visualPrefixes_.find(prefix); it != visualPrefixes_.end())
            visualPrefixes_.erase(it);
    }

    bool Assets::HasPrefixedVisuals(std::string_view prefix) const
    {
        return visualPrefixes_.contains(prefix);
    }

    const Node* Assets::Visual(std::string_view name) const
    {
        const auto it = visuals_.find(name);
        return it == visuals_.end() ? nullptr : it->second;
    }

    bool Assets::Locate(std::string_view path, std::string_view basePackage, std::string& packageOut,
                        std::string& nameOut) const
    {
        static const std::pair<std::string_view, std::string_view> kSchemes[] = {
            { "sharedres://", "xam.shrdres" }, { "xam://", "xam.xam" }, { "controlpack://", "xam.controlp" },
            // xam 0x816CCC60: "skin://" is xam.xex's own "skin" resource (the HUD skin's base, 0x816CE8B0).
            { "skin://", "xam.skin" } };
        std::string_view package = basePackage, name = path;
        bool themed = false;
        // The dash's locator resolver (17559 dash.xex sub_92181A80) compares its schemes with _wcsnicmp
        // (sub_92198F58): "Common://" is "common://".
        auto hasScheme = [&](std::string_view scheme) {
            if (path.size() <= scheme.size())
                return false;
            for (size_t i = 0; i < scheme.size(); i++)
                if (std::tolower(static_cast<unsigned char>(path[i])) != std::tolower(static_cast<unsigned char>(scheme[i])))
                    return false;
            return true;
        };
        for (const auto& [scheme, target] : themeSchemes_)
            if (hasScheme(scheme))
            {
                package = target;
                name = path.substr(scheme.size());
                themed = true;
            }
        for (const auto& [scheme, target] : kSchemes)
            if (!themed && hasScheme(scheme))
            {
                package = target;
                name = path.substr(scheme.size());
            }
        // xzp://<package>/<entry>: the runtime's own locator (not XUI's) for any loaded package, such as an older
        // dashboard's added with AddPackage ("xzp://dash9199.controlp/defaultbackground.jpg").
        if (path.starts_with("xzp://"))
        {
            const std::string_view rest = path.substr(6);
            const size_t slash = rest.find('/');
            if (slash == std::string_view::npos)
                return false;
            package = rest.substr(0, slash);
            name = rest.substr(slash + 1);
        }
        if (name.find("://") != std::string_view::npos)
            return false; // file:// and other schemes: not packaged
        packageOut = package;
        nameOut = name;
        return true;
    }

    const Package::Entry* Assets::FindEntry(std::string_view path, std::string_view basePackage) const
    {
        std::string packageName, entryName;
        if (!Locate(path, basePackage, packageName, entryName))
            return nullptr;
        const std::string_view package = packageName, name = entryName;
        // The HUD skin's relative paths: the skin's own package first (huduiskin.xex 1888 ... 9199 carries its images
        // with skin.xur: kbrd.png ...), then XAM's skin package (17559's huduiskin has skin.xur alone).
        // xam.xex's shrdres / xam packages: huduiskin.xex's of the same name first, where 8495 ... 9199 keep them
        // (17559's huduiskin has neither).
        if (package == "xam.shrdres" || package == "xam.xam")
            if (const Package* moved = FindPackage("huduiskin." + std::string(package.substr(4))))
                if (const Package::Entry* e = moved->Find(name))
                    return e;
        if (package == kSkinBase)
            if (const Package* own = FindPackage("huduiskin.skin"))
                if (const Package::Entry* e = own->Find(name))
                    return e;
        const Package* p = FindPackage(package);
        return p ? p->Find(name) : nullptr;
    }

    const Image* Assets::LoadImage(std::string_view path, std::string_view basePackage)
    {
        const std::string key = std::string(basePackage) + "|" + std::string(path);
        std::lock_guard lock(imagesMutex_);
        if (const auto it = images_.find(key); it != images_.end())
            return it->second.get();
        std::unique_ptr<Image> image;
        const Package::Entry* e = FindEntry(path, basePackage);
        std::string error;
        if (!e)
            Log("System UI: image {} (base {}) not found", path, basePackage);
        else if (image = std::make_unique<Image>(); !DecodeImage(e->data, e->size, *image, error))
        {
            Log("System UI: image {}: {}", path, error);
            image.reset();
        }
        return images_.emplace(key, std::move(image)).first->second.get();
    }
}
