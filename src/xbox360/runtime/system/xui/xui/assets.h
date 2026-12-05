#pragma once

// The system UI's assets as XAM 17559 finds them (tools/scripts/extract_system_ui.py writes them): XUI packages named
// <module>.<resource>.xzp, the HUD skin and the system fonts.
//
// Paths in scenes are XUI resource locators: "sharedres://x.png" = xam.xex's "shrdres" package, "xam://x.png" = its
// "xam" package, "controlpack://x" = its "controlp" package; a relative path is relative to the package of the scene
// (or skin) that names it. The HUD skin is huduiskin.xex's skin.xur; XAM loads it with xam.xex's "skin" package as its
// base, which holds the images the skin names (Blade_dark.png, ...).

#include "xui/font.h"
#include "xui/image.h"
#include "xui/package.h"
#include "xui/xur.h"

#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace xui
{
    class Assets
    {
    public:
        // Loads every package and font in `dir`. Returns false (with a reason) if the skin or the fonts are missing.
        bool Load(const std::filesystem::path& dir, std::string& error);

        // A package from elsewhere, as scenes' paths will name it (an older dashboard's "dash6719.dashmain": the
        // launcher's era themes). Replaces one of that name.
        bool AddPackage(std::string name, std::vector<uint8_t> data, std::string& error, bool version8Control = false);
        // Every package in `dir` in place of the one of that name (an older dashboard's system update: its Guide, skin
        // and XAM scenes, system_ui/<update>/), and the HUD skin again if huduiskin.skin is one of them. What was
        // loaded from the packages it replaces stays alive (elements may point at it) but is no longer found.
        // The base folder's package it replaced stays as "base:<name>" (kBasePrefix): the runtime reads 17559's string
        // tables by index (XamStrings, hud.xex's Strings), which the older tables number differently.
        bool ReplacePackages(const std::filesystem::path& dir, std::string& error);
        static constexpr const char* kBasePrefix = "base:";
        const Package* FindPackage(std::string_view name) const; // "xam.shrdres"
        // Packages this set lacks are looked up in `other` too (the system UI's assets: the dash's, which hold the
        // Guide apps' own packages their HUD panes draw from). `other` must outlive this set.
        void SetFallbackPackages(const Assets* other) { fallbackPackages_ = other; }
        // A scene of a package (cached); null (logged once) if missing or unreadable.
        const Scene* LoadScene(std::string_view package, std::string_view entry);
        // A string table of a package (cached).
        const std::vector<std::string>* Strings(std::string_view package, std::string_view entry);

        // Skin visuals by name (the XuiVisual children of the skin's canvas, nested ones included).
        const Node* Visual(std::string_view name) const;
        // A visual for a control: the theme skins' first (SetThemeSkins), then the HUD skin's; with the scene it is
        // in and the package its paths are relative to. False if none has it.
        // `from` / `fromPackage`: the scene and package of the element asking. While an older system update's skin is
        // loaded (ReplacePackages), a scene of a base-folder package it did not replace (17559's Guide.Friends, Messages)
        // and the base skin's own visuals take the base skin's visual first: they were laid out for it.
        bool FindVisual(std::string_view name, const Node*& node, const Scene*& scene, std::string& base,
                        const Scene* from = nullptr, std::string_view fromPackage = {}) const;
        // Skins whose visuals come before the HUD skin's (package, scene), first first: an older dashboard's (its
        // BladeSkin.xur and skin.xur) while the launcher shows its era; packages that are not there are skipped. An empty
        // list goes back to the HUD skin alone.
        bool SetThemeSkins(const std::vector<std::pair<std::string, std::string>>& skins, std::string& error);
        // The skin of the scenes of packages whose name starts with `packagePrefix` (a Guide app drawn in XAM's HUD:
        // "guide.beacons.xex" with huduiskin.skin's skin.xur): FindVisual for one of their elements looks there after
        // the prefixed visuals and does not use the theme skins (the dash's). False if the skin cannot be read.
        // `imageBase`: the package the skin's relative paths are relative to (empty: its own). The HUD skin's is
        // xam.skin: XAM sets "skin://" (xam.xex's "skin" resource) as its base (xam 0x816CE8B0).
        bool SetPackageSkin(const std::string& packagePrefix, const std::string& package, const std::string& entry,
                            const std::string& imageBase = {});
        // XuiLoadVisualFromBinary(path, prefix) (xam 0x817C62C0): a skin's visuals registered as prefix + Id, found by
        // FindVisual under that name before the others (XUI's lookup, 0x817C2490, tries prefix + name, then name: the
        // caller asks for both). XuiFreeVisuals(prefix) drops them. False if the scene cannot be read.
        bool LoadPrefixedVisuals(std::string_view package, std::string_view entry, std::string_view prefix);
        void FreePrefixedVisuals(std::string_view prefix);
        bool HasPrefixedVisuals(std::string_view prefix) const;
        // Locator schemes resolved to other packages first ("common://" -> "dash6719.dashcomm", "sharedres://" -> an
        // older XAM's): an older dashboard's own while the launcher shows its era. Empty: XAM 17559's alone.
        void SetThemeSchemes(std::vector<std::pair<std::string, std::string>> schemes) { themeSchemes_ = std::move(schemes); }
        const Scene* SkinScene() const { return skin_.get(); }
        static constexpr const char* kSkinBase = "xam.skin";

        // An image by locator, relative to `basePackage`; null (logged once) if it cannot be found or decoded.
        const Image* LoadImage(std::string_view path, std::string_view basePackage);
        // Raw bytes of an entry by locator (sounds).
        const Package::Entry* FindEntry(std::string_view path, std::string_view basePackage) const;
        // A scene by locator ("controlpack://aurascene.xur": an XuiImage whose picture is a scene), relative to
        // `basePackage`; `package` receives the package it is in (its own relative paths).
        const Scene* LoadSceneAt(std::string_view path, std::string_view basePackage, std::string* package = nullptr);
        // A locator's package and entry (the schemes, xzp://, a relative path's base package); false for file://.
        bool Locate(std::string_view path, std::string_view basePackage, std::string& package, std::string& name) const;

        Font& DefaultFont() { return *fonts_.at("Xbox TC"); }
        // The font a character is drawn with: the default's when it has the glyph, else the first other system font
        // that does (xenonjklatin.xtt's Japanese / Korean, as the console's text falls back for the 1888 language
        // list's names), else the default's.
        Font& FontFor(char32_t c);
        // A system font file in place of the loaded one of its name (or added): the console's full NAND fonts over the
        // flash's Latin-only parts (system_ui's xenonclatin.xtt / xenonjklatin.xtt are those parts, without the Japanese
        // and Korean glyphs). Before anything is drawn.
        bool ReplaceFont(const std::filesystem::path& file, std::string& error);
        // XuiRegisterTypeface: a typeface name (a text's Font property) for a font file loaded with the system fonts
        // ("file://media:/SegoeXbox-Light.xtt" or its file name) and the typeface its missing glyphs fall back to
        // (empty: the default font's chain). False when no such file was loaded. Each XUI registers its own: XAM's
        // XUI and the dash's are separate (the dash, FUN_922655D8, registers "Segoe Light"; XAM does not).
        bool RegisterTypeface(std::string name, std::string_view file, std::string fallback = {});
        // A text's font: its Font property's registered typeface, else the default (XUI's default typeface).
        Font& TypefaceFont(std::string_view typeface);
        // The font a character is drawn with in that typeface: the typeface's font when it has the glyph, then its
        // fallback typefaces', then FontFor(c).
        Font& FontFor(std::string_view typeface, char32_t c);

    private:
        bool LoadSkin(std::string& error);

        std::map<std::string, Package, std::less<>> packages_;
        std::map<std::string, std::unique_ptr<Scene>, std::less<>> scenes_;
        std::map<std::string, std::vector<std::string>, std::less<>> strings_;
        std::map<std::string, std::unique_ptr<Image>, std::less<>> images_;
        std::mutex imagesMutex_; // LoadImage runs on the overlay's drawing threads
        std::map<std::string, std::unique_ptr<Font>, std::less<>> fonts_;
        std::map<std::string, std::string, std::less<>> fontFiles_; // lower-case file name -> font name
        struct Typeface
        {
            std::string font, fallback;
        };
        std::map<std::string, Typeface, std::less<>> typefaces_;
        std::unique_ptr<Scene> skin_ = std::make_unique<Scene>();
        std::map<std::string, const Node*, std::less<>> visuals_;
        // The base folder's HUD skin and its visuals while an older one is loaded (else null / empty), and the base
        // folder's packages no older system update replaced.
        const Scene* baseSkin_ = nullptr;
        std::map<std::string, const Node*, std::less<>> baseVisuals_;
        std::set<std::string, std::less<>> basePackages_;
        // The replaced HUD skins' visuals the current one does not have (LoadSkin), with their (retired) scene.
        std::map<std::string, std::pair<const Node*, const Scene*>, std::less<>> skinFallback_;
        const Assets* fallbackPackages_ = nullptr;
        struct ThemeVisual
        {
            const Node* node;
            const Scene* scene;
            std::string base;
        };
        std::map<std::string, ThemeVisual, std::less<>> themeVisuals_;
        std::map<std::string, ThemeVisual, std::less<>> prefixedVisuals_; // LoadPrefixedVisuals: prefix + Id
        // SetPackageSkin: per package prefix, that skin's visuals (before the theme skins, which those scenes skip).
        std::vector<std::pair<std::string, std::map<std::string, ThemeVisual, std::less<>>>> packageSkins_;
        std::set<std::string, std::less<>> visualPrefixes_;
        // A package's own Skin.xur (a Guide module's: Guide.Beacons' btn_Beacons_JumpInList ...), indexed on its
        // first use: its visuals come before XAM's skin for that package's scenes. Guide modules
        // only ("guide."), and not those SetPackageSkin gave a skin.
        struct PackageSkin
        {
            const Scene* scene = nullptr;
            std::map<std::string, const Node*, std::less<>> visuals;
        };
        mutable std::map<std::string, PackageSkin, std::less<>> ownSkins_;
        const PackageSkin* PackageSkinOf(std::string_view package) const;
        std::vector<std::pair<std::string, std::string>> themeSchemes_;
        // ReplacePackages: what came from replaced packages, kept for the elements that point at it.
        std::vector<Package> retiredPackages_;
        std::vector<std::unique_ptr<Scene>> retiredScenes_;
        std::vector<std::unique_ptr<Image>> retiredImages_;
    };
}
