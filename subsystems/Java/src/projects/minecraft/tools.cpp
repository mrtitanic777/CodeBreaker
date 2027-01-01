// cb-unity: alone (helpers named for what they do here)
#include "java/projects/minecraft/tools.hpp"

#include <algorithm>
#include <format>
#include <system_error>

#include "core/fs.hpp"
#include "core/bytes.hpp"
#include "core/http.hpp"
#include "core/log.hpp"
#include "core/text.hpp"
#include "java/projects/minecraft/port_input.hpp"
#include "java/projects/minecraft/workspace.hpp"
#include "java/projects/minecraft/achievements.hpp"
#include "java/projects/minecraft/applet_ping.hpp"
#include "java/projects/minecraft/content.hpp"
#include "java/projects/minecraft/controller_nav.hpp"
#include "java/projects/minecraft/edition.hpp"
#include "java/projects/minecraft/jar.hpp"
#include "java/projects/minecraft/keybind_mark.hpp"
#include "java/projects/minecraft/render_fix.hpp"
#include "java/projects/minecraft/sound_fix.hpp"
#include "java/projects/minecraft/ui_mark.hpp"

namespace cb::java::projects::minecraft {

namespace {

namespace stdfs = std::filesystem;
namespace mc_ws = cb::java::projects::minecraft::workspace;

constexpr int kOk = 0, kProblem = 1, kUsage = 2;

void say_out(std::string_view s) { cb::out("{}\n", s); }
void say_err(std::string_view s) { cb::err("{}\n", s); }

std::string native(const stdfs::path& p) {
    stdfs::path q = p;
    return q.make_preferred().string();
}

std::string yes_no(bool b) { return b ? "True" : "False"; }

std::optional<std::string> opt_value(const cli::Args& a, std::string_view name) {
    auto v = a.value(name);
    if (v && v->empty()) return std::nullopt;
    return v;
}

cli::Positional pos(std::string name, std::string help, bool required = true) {
    return cli::Positional{std::move(name), std::move(help), required};
}
cli::Option opt(std::string name, std::string help, std::string value_name = "VALUE", std::string default_value = "") {
    return cli::Option{std::move(name), "", std::move(help), cli::Arg::Value, std::move(value_name), std::move(default_value)};
}
cli::Option flag(std::string name, std::string help) { return cli::Option{std::move(name), "", std::move(help), cli::Arg::Flag, "", ""}; }

// The Minecraft edition profiles --edition takes.
const std::vector<std::string> kEditions = {"rubydung", "indev", "infdev", "alpha", "beta", "release"};

const std::string kTranspile = "Transpile", kConsole = "Console port", kRewrite = "Rewrites of an emitted tree";

// ---- the tools --------------------------------------------------------------------------------------------------------------

int achievements_tool(const cli::Args& a) {
    namespace ach = achievements;
    const stdfs::path code_dir = fs::from_text(a.required("code_dir"));
    std::error_code ec;
    if (!stdfs::is_directory(code_dir, ec)) {
        say_err("ERROR: not a directory: " + a.required("code_dir"));
        return kUsage;
    }
    ach::RunOptions options;
    options.tier = ach::parse_tier(a.value_or("profile", "retail")).value_or(ach::Tier::Retail);
    options.delivery = a.value_or("delivery", "online");
    if (const auto lang = opt_value(a, "lang")) options.lang_file = fs::from_text(*lang);
    if (const auto title = opt_value(a, "title-id")) options.title_id = *title;
    if (const auto content = opt_value(a, "content-dir")) options.content_dir = fs::from_text(*content);
    const ach::RunResult res = ach::run(code_dir, fs::from_text(a.required("out_dir")), options);
    const ach::Mapping& m = res.mapping;
    say_out(std::format("Found {} achievement(s) -> {} profile, {} gamerscore (limit {})", res.count, ach::tier_name(m.tier), m.total_score, m.limit));
    for (const std::string& w : m.warnings) say_out("  WARNING: " + w);
    say_out(std::format("  icons: {} auto-wired, {} need manual art{}", res.icons.wired.size(), res.icons.unresolved.size(),
                        res.content_dir ? "   (atlases: " + native(*res.content_dir) + ")" : std::string()));
    for (std::size_t i = 0; i < res.icons.unresolved.size() && i < 6; ++i)   // WHY, not just a count -- a silent 0 hid this
        say_out(std::format("    - {}: {}", res.icons.unresolved[i].key, res.icons.unresolved[i].reason));
    if (res.icons.unresolved.size() > 6) say_out(std::format("    - ... and {} more (see ACHIEVEMENTS.md)", res.icons.unresolved.size() - 6));
    say_out(std::format("  title id: 0x{}{}", res.title_id, res.title_suggested ? " (suggested -- verify no collision)" : ""));
    say_out("  report: " + native(res.report));
    std::string code;
    for (const stdfs::path& p : res.code) code += (code.empty() ? "" : ", ") + native(p.filename());
    say_out(std::format("  xlast:  {}   code: {}", native(res.xlast), code));
    return kOk;
}

int ui_mark_tool(const cli::Args& a) {
    const stdfs::path dir = fs::from_text(a.required("dir"));
    std::error_code ec;
    if (!stdfs::is_directory(dir, ec)) {
        say_err("ERROR: not a directory: " + a.required("dir"));
        return kUsage;
    }
    std::vector<std::string> extra;
    const std::string extra_list = a.value_or("extra", "");
    for (const std::string_view name : text::split(extra_list, ',')) {
        const std::string_view trimmed = text::trim(name);
        if (!trimmed.empty()) extra.emplace_back(trimmed);
    }
    const bool dry = a.flag("dry-run");
    const ui_mark::Result res = ui_mark::run(dir, dry, extra);
    std::size_t total = 0;
    for (const auto& [cls, marks] : res.marked) total += marks.size();
    say_out(std::format("UI classes: {}   methods {}: {}   (already-marked skipped: {})", res.classes.size(), dry ? "that would be marked" : "marked", total, res.skipped));
    if (dry) {
        std::size_t shown = 0;
        for (const auto& [cls, marks] : res.marked) {
            if (shown++ >= 20) break;
            say_out(std::format("  {} ({})", cls, marks.size()));
        }
    } else if (res.index) {
        say_out("  index: " + native(*res.index));
    }
    return kOk;
}

int keybind_mark_tool(const cli::Args& a) {
    const stdfs::path dir = fs::from_text(a.required("dir"));
    std::error_code ec;
    if (!stdfs::is_directory(dir, ec)) {
        say_err("ERROR: not a directory: " + a.required("dir"));
        return kUsage;
    }
    const bool dry = a.flag("dry-run");
    const keybind_mark::Result res = keybind_mark::run(dir, dry);
    say_out(std::format("keyboard key-press sites {}: {}   (already-marked skipped: {})", dry ? "that would be tagged" : "tagged", res.sites.size(), res.skipped));
    if (!dry && res.index) say_out("  index: " + native(*res.index));
    return kOk;
}

int sound_fix_tool(const cli::Args& a) {
    const sound_fix::Report r = sound_fix::run(fs::from_text(a.required("out_dir")));
    if (r.sites == 0) say_out("No sound guard sites to rewrite (already applied, or none present).");
    for (const auto& f : r.files) say_out(std::format("  {:<22} -> {} SFX + {} music site(s) routed to the XACT bridge", f.file, f.sfx, f.music));
    if (r.sites != 0) say_out(std::format("Sound bypass applied: {} site(s) across {} file(s).", r.sites, r.files.size()));
    if (!r.stranded.empty()) {
        say_out(std::format("WARNING: soundPoolSounds null-guard survived in: {} (guard shape changed; update the sound fix).", text::join(r.stranded, ", ")));
        return kProblem;
    }
    return kOk;
}

int controller_nav_tool(const cli::Args& a) {
    const controller_nav::Result r = controller_nav::run(fs::from_text(a.required("out_dir")));
    say_out(std::format("controller menu nav: GuiScreen.h={} GuiScreen.cpp={} call-site={}", yes_no(r.guiscreen_h), yes_no(r.guiscreen_cpp), yes_no(r.callsite)));
    if (!r.missing.empty()) {
        say_out("WARNING: anchor(s) not found -> menus may be un-navigable: " + text::join(r.missing, "; "));
        return kProblem;
    }
    return kOk;
}

int render_fix_tool(const cli::Args& a) {
    const render_fix::Report r = render_fix::run(fs::from_text(a.required("out_dir")));
    say_out(std::format("render-fix: updateRenderers budget={} site(s), hurt-camera NaN guard={} site(s)", r.update, r.hurt));
    if (!r.stranded.empty()) {
        say_out(std::format("WARNING: a render-fix trigger survived in: {} (shape changed; update the render fix). The first in-game frame may hang on \"Spawning\" or render invisible.",
                            text::join(r.stranded, "; ")));
        return kProblem;
    }
    return kOk;
}

int applet_ping_tool(const cli::Args& a) {
    const applet_ping::Report r = applet_ping::run(fs::from_text(a.required("out_dir")));
    if (r.sites == 0) say_out("No applet ping sites to rewrite (already applied, or none present).");
    for (const auto& f : r.files) say_out(std::format("  {:<22} -> {} applet ping site(s) neutralized", f.file, f.sites));
    if (r.sites != 0) say_out(std::format("Applet ping removed: {} site(s) across {} file(s).", r.sites, r.files.size()));
    if (!r.stranded.empty()) {
        say_out(std::format("WARNING: a getDocumentBase()->openStream() try survived in: {} (shape changed; update the applet-ping fix).", text::join(r.stranded, ", ")));
        return kProblem;
    }
    return kOk;
}

// `decompile VERSION WORKSPACE`: a version downloaded, remapped, decompiled and patched. A failure is the source maker's exit code (4).
int decompile_tool(const JavaData& data, const cli::Args& a) {
    jar::DecompileOptions options;
    options.gl_constants = data.path({"projects", "minecraft", "gl_constants.json"});
    options.side = a.value_or("side", "any");
    options.on_output = [](std::string_view line) { say_out("  " + std::string(line)); };
    try {
        const stdfs::path src = jar::decompile(a.required("version"), fs::from_text(a.required("workspace")), options);
        say_out(std::format("Decompiled Minecraft {} -> {}", a.required("version"), native(src)));
        say_out(std::format("  feed it to: codebreaker java convert \"{}\" <out_dir>", native(src)));
    } catch (const jar::DecompileError& e) {
        say_err(std::format("ERROR: {}", e.what()));
        return 4;
    }
    return kOk;
}

// ---- the declarations -------------------------------------------------------------------------------------------------------

std::vector<run::Tool> tools_of(const JavaData& data) {
    return {
        {"decompile", "decompile a Minecraft version to Java source (downloaded, remapped with its mappings, decompiled and patched by CodeBreaker)", kTranspile,
         {pos("version", "Minecraft version id (a1.2.6, b1.6.6, c0.30_01c, inf-20100618)"),
          pos("workspace", "workspace folder; the source lands under <workspace>/minecraft_*/src"),
          opt("--side", "any (the game and its server), client or server: only that one is downloaded and decompiled", "NAME", "any")},
         {{"side", {"any", "client", "server"}}}, [data](const cli::Args& a) { return decompile_tool(data, a); }, "convert"},
        {"achievements", "map the program's achievements to the console system (XLAST and the unlock seam)", kConsole,
         {pos("code_dir", "converted C++ (or Java) tree to scan"), pos("out_dir", "output folder for ACHIEVEMENTS.md, achievements.xlast, Achievements.*"),
          opt("--lang", "a .lang file for names and descriptions", "FILE"),
          opt("--profile", "gamerscore budget: retail (1000/99) or arcade (200/12)", "NAME", "retail"),
          opt("--delivery", "online: write to the profile over LIVE; local: track locally; off", "NAME", "online"),
          opt("--title-id", "self-issued 32-bit Title ID in hex (FFFE1234); omit to suggest one", "HEX"),
          opt("--title-name", "game name the suggested Title ID is derived from", "NAME"),
          opt("--content-dir", "folder with the texture atlases the achievement art is cropped from (default: next to out_dir)", "DIR")},
         {{"profile", {"retail", "arcade"}}, {"delivery", {"online", "local", "off"}}}, achievements_tool, "xact"},
        {"sound-fix", "route sound effects to the XACT bridge by dropping the empty-OGG-pool null guard in SoundManager", kRewrite,
         {pos("out_dir", "converted output folder, rewritten in place")}, {}, sound_fix_tool, "reflect-factories"},
        {"controller-nav", "inject console menu navigation (D-pad) into GuiScreen", kRewrite,
         {pos("out_dir", "converted output folder, rewritten in place")}, {}, controller_nav_tool, "sound-fix"},
        {"render-fix", "the two console render fixes: a chunk-rebuild budget per frame and the hurt-camera NaN guard", kRewrite,
         {pos("out_dir", "converted output folder, rewritten in place")}, {}, render_fix_tool, "controller-nav"},
        {"applet-ping", "neutralise the applet host ping in setLevel so the world is set unconditionally on console", kRewrite,
         {pos("out_dir", "converted output folder, rewritten in place")}, {}, applet_ping_tool, "render-fix"},
        {"ui-mark", "tag every UI function with a greppable CBJ-UI marker and an index", kRewrite,
         {pos("dir", "converted C++ tree to mark"), flag("--dry-run", "report what would be marked without editing"),
          opt("--extra", "comma-separated extra UI class names", "NAMES")},
         {}, ui_mark_tool, "applet-ping"},
        {"keybind-mark", "tag every hardcoded keyboard key press with a greppable CBJ-KEYBIND marker and KEYBIND_INDEX.md", kRewrite,
         {pos("dir", "converted C++ tree to mark"), flag("--dry-run", "report what would be tagged without editing")}, {}, keybind_mark_tool, "ui-mark"},
    };
}

std::vector<run::ToolOption> options_of() {
    return {
        {"convert", opt("--mc-version", "decompile this Minecraft version (downloaded, remapped and decompiled by CodeBreaker) and convert its source in "
                                        "one step; needs the network: `convert --mc-version ID OUT_DIR`", "ID"), {}, "mc_version"},
        {"convert", opt("--mc-workspace", "workspace for the decompile step (default <out_dir>/_decompiled)", "DIR"), {}, ""},
        {"convert", opt("--edition", "force the Minecraft edition profile (rubydung, indev, infdev, alpha, beta, release); else inferred", "NAME"), kEditions, "edition"},
        {"signatures", opt("--edition", "use this edition profile's package roles (else the default profile)", "NAME"), kEditions, "edition"},
        {"vcxproj", opt("--edition", "classify files with this edition profile's .filters taxonomy", "NAME"), kEditions, "edition"},
    };
}

SourceMaker source_of(const JavaData& data) {
    SourceMaker s;
    s.option = "mc_version";
    s.workspace_option = "mc-workspace";
    s.announce = [](std::string_view id) { return std::format("Decompiling Minecraft {} (CodeBreaker's own preparation and Fernflower)...", id); };
    s.step_title = [](std::string_view id) { return std::format("Decompiling Minecraft {}", id); };
    s.make = [data](std::string_view id, const stdfs::path& workspace, const std::function<void(std::string_view)>& on_output) {
        jar::DecompileOptions options;
        options.gl_constants = data.path({"projects", "minecraft", "gl_constants.json"});
        options.on_output = on_output;
        try {
            return jar::decompile(id, workspace, options);
        } catch (const jar::DecompileError& e) {
            throw SourceError(e.what());
        }
    };
    return s;
}

// What `port` does with a Minecraft workspace as its input.
PortHooks port_hooks() {
    PortHooks h;
    h.recogniser = recogniser();
    h.describe = [](const port::Plan& p) {
        std::vector<std::string> lines;
        if (p.kind != port::SourceKind::ProjectWorkspace) return lines;
        lines.push_back(std::format("  workspace: {} (Minecraft {})", native(*p.workspace), p.version.empty() ? "?" : p.version));
        lines.push_back(std::format("  source: {} ({} .java file(s))", native(*p.java_src), p.java_files));
        if (p.jar) lines.push_back("  jar: " + native(*p.jar));
        lines.push_back(std::format("  libraries: {} jar(s)", p.libraries.size()));
        lines.push_back("  entry: " + (p.entry_class.empty() ? std::string("(none found)") : p.entry_class));
        return lines;
    };
    // The original tooling's mapping slips: a field mapped on a class that only inherits it leaves references the source does not declare. The
    // conversion reads a repaired copy (the workspace is left as it is).
    h.repair_source = [](const port::Plan& p, const stdfs::path& java_dir, const std::function<void(std::string_view)>& say) {
        if (p.kind != port::SourceKind::ProjectWorkspace || !p.workspace) return java_dir;
        const std::vector<mc_ws::FieldRepair> repairs =
            mc_ws::find_field_repairs(*p.workspace / "conf" / "mappings.tiny", java_dir,
                                      fs::to_text(java_dir).find("minecraft_server") != std::string::npos ? "server" : "client");
        if (repairs.empty()) return java_dir;
        for (const auto& r : repairs)
            say(std::format("  mapping fix: {}.{} is {}.{} (the field is declared there)", r.owner, r.named, r.holder, r.declared));
        const stdfs::path repaired = p.root / "_source";
        std::error_code ec;
        stdfs::remove_all(repaired, ec);
        const std::size_t files = mc_ws::write_repaired_source(java_dir, repaired, repairs);
        say(std::format("  {} file(s) repaired -> {}", files, native(repaired)));
        return repaired;
    };
    // a Minecraft workspace's downloaded sounds and music (game/assets, by its index) as the minecraft.net/resources/ tree the game
    // asks for: the PC network layer serves it from Content/resources (Network.cpp)
    h.copy_resources = [](const port::Plan& p, const stdfs::path& project, const std::function<void(std::string_view)>& say) {
        if (p.kind != port::SourceKind::ProjectWorkspace) return;
        const std::optional<mc_ws::Workspace> ws = mc_ws::find(p.input);
        if (!ws) return;
        // what the workspace never downloaded (Indev's music: the original tool's launcher fetches it from the address the index names) is
        // fetched the same way, checked against the index's hash, and kept in the workspace so it is fetched once
        const mc_ws::Fetch fetch = [](const std::string& url) {
            const Bytes body = http::get(url);
            return std::string(body.begin(), body.end());
        };
        const mc_ws::ResourceCopy rc = mc_ws::copy_resources(*ws, project / "Content" / "resources", fetch);
        for (const std::string& f : rc.failed) say("  not fetched: " + f);
        say(std::format("  {} sound and music file(s) -> {}{}{}", rc.copied, native(project / "Content" / "resources"),
                        rc.fetched > 0 ? std::format("  ({} fetched into the workspace first)", rc.fetched) : std::string(),
                        rc.missing > 0 ? std::format("  ({} still missing: they stay silent)", rc.missing) : std::string()));
    };
    h.map_achievements = [](const port::Plan& p) {
        achievements::RunOptions ao;
        ao.lang_file = p.lang;
        const achievements::RunResult res = achievements::run(p.project, p.project, ao);
        return std::format("{} achievement(s), title id 0x{}", res.count, res.title_id);
    };
    return h;
}

}  // namespace

Contribution contribution(const JavaData& data) {
    Contribution c;
    c.tools = tools_of(data);
    c.options = options_of();
    c.source = source_of(data);
    c.port = port_hooks();
    c.profile_of = [](const ProjectOptions& given) -> std::optional<std::string> {
        const auto it = given.find("edition");
        if (it == given.end() || it->second.empty()) return std::nullopt;
        return edition::resolve(it->second);
    };
    c.sound_demand = [](const stdfs::path& java_dir) {
        const content::Assets assets = content::scan_assets(java_dir);
        console::xact::SoundDemand demand;
        for (const auto& [event, users] : assets.sounds) demand.sounds.push_back(event);
        for (const auto& [family, users] : assets.step_sounds) demand.families.push_back(family);
        demand.family_prefixes = {"step", "dig"};         // StepSound("stone") -> step_stone, dig_stone
        demand.shared_samples = {{"dig", "step"}};       // the early game has no dig oggs: dig plays the step samples
        demand.program = "Minecraft";
        return demand;
    };
    return c;
}

}  // namespace cb::java::projects::minecraft
