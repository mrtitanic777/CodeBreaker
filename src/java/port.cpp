// java/port.cpp -- see port.hpp.
#include "java/port.hpp"

#include <cctype>
#include <format>
#include <system_error>

#include "core/fs.hpp"
#include "core/text.hpp"
#include "java/console/project_scan.hpp"
#include "formats/zip.hpp"

namespace cb::java::port {

namespace {

namespace stdfs = std::filesystem;

bool pt_is_jar(const stdfs::path& p) {
    const std::string ext = text::lower(fs::to_text(p.extension()));
    return ext == ".jar" || ext == ".zip";
}

}  // namespace

std::optional<Platform> parse_platform(std::string_view text) {
    std::string t;
    for (const char c : text)
        if (c != ' ' && c != '-' && c != '_') t += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (t == "pc" || t == "pcopengl" || t == "windows" || t == "opengl") return Platform::Pc;
    if (t == "xbox360" || t == "360" || t == "x360" || t == "xbox") return Platform::Xbox360;
    return std::nullopt;
}

std::string_view platform_id(Platform platform) { return platform == Platform::Xbox360 ? "xbox360" : "pc_opengl"; }
std::string_view platform_title(Platform platform) { return platform == Platform::Xbox360 ? "Xbox 360" : "PC"; }

std::string kind_title(const Plan& plan) {
    if (plan.kind == SourceKind::ProjectWorkspace && !plan.title.empty()) return plan.title;
    return std::string(kind_title(plan.kind));
}

std::string_view kind_title(SourceKind kind) {
    switch (kind) {
        case SourceKind::JavaTree: return "a Java source folder";
        case SourceKind::GameFolder: return "a decompiled game folder";
        case SourceKind::ProjectWorkspace: return "a project workspace";
        case SourceKind::SourceJar: return "a jar of Java source";
        case SourceKind::ClassJar: return "a game jar";
        case SourceKind::Unknown: break;
    }
    return "something that is not a Java program";
}

double step_weight(std::string_view step) {
    if (step.starts_with("Build")) return 60;
    if (step.starts_with("Decompile")) return 30;
    if (step.starts_with("Convert")) return 15;
    if (step.find("audio") != std::string_view::npos) return 8;
    if (step.starts_with("Unpack")) return 2;
    return 3;
}

std::string project_name(std::string_view stem) {
    std::string out;
    for (const char c : stem) out += std::isalnum(static_cast<unsigned char>(c)) ? c : '_';
    if (out.empty() || std::isdigit(static_cast<unsigned char>(out.front()))) out.insert(out.begin(), 'P');
    return out;
}

JarCounts count_jar(const stdfs::path& jar) {
    JarCounts counts;
    const formats::ZipArchive zip = formats::ZipArchive::open(jar);
    for (const formats::ZipArchive::Entry& e : zip.entries()) {
        if (e.is_directory()) continue;
        if (e.name.ends_with(".java")) ++counts.java;
        else if (e.name.ends_with(".class")) ++counts.classes;
    }
    return counts;
}

std::size_t extract_java_sources(const stdfs::path& jar, const stdfs::path& dest) {
    const formats::ZipArchive zip = formats::ZipArchive::open(jar);
    std::size_t written = 0;
    for (const formats::ZipArchive::Entry& e : zip.entries()) {
        if (e.is_directory() || !e.name.ends_with(".java")) continue;
        if (e.name.find("..") != std::string::npos || e.name.starts_with('/')) continue;   // never outside dest
        const stdfs::path target = dest / fs::from_text(e.name);
        fs::make_dirs(target.parent_path());
        const Bytes data = zip.read(e);
        fs::write_file(target, ByteView(data.data(), data.size()));
        ++written;
    }
    return written;
}

Plan plan(const stdfs::path& input_in, Platform platform, const std::optional<stdfs::path>& out_root, const Recogniser& recogniser) {
    Plan p;
    p.platform = platform;
    std::error_code ec;
    p.input = stdfs::absolute(input_in, ec).lexically_normal();
    if (!p.input.has_filename()) p.input = p.input.parent_path();
    const std::string stem = fs::to_text(p.input.stem());
    p.name = project_name(stem);
    p.root = out_root ? stdfs::absolute(*out_root, ec).lexically_normal() : p.input.parent_path() / (fs::to_text(p.input.filename().stem()) + "-converted");
    p.project = p.root / p.name;

    const std::string program = recogniser.program.empty() ? std::string("program") : recogniser.program;
    const auto version_of = [&](std::string_view name) { return recogniser.version_from_name ? recogniser.version_from_name(name) : std::string(); };
    const std::optional<Workspace> workspace =
        recogniser.workspace && stdfs::exists(p.input, ec) && !(stdfs::is_regular_file(p.input, ec) && pt_is_jar(p.input)) ? recogniser.workspace(p.input) : std::nullopt;
    if (workspace) {
        // a project's workspace, dropped anywhere inside: the program's whole source (the project says which), its jar, the libraries, the version
        p.kind = SourceKind::ProjectWorkspace;
        p.workspace = workspace->root;
        p.java_src = workspace->java_src;
        p.java_files = workspace->java_files;
        p.jar = workspace->jar;
        p.libraries = workspace->libraries;
        p.entry_class = workspace->entry_class;
        p.version = workspace->version;
        p.title = workspace->title;
        p.what = workspace->what;
        p.converted = workspace->converted;
        const console::project_scan::Resolved r = console::project_scan::resolve(workspace->project, recogniser.scan);
        p.resources = r.resources;
        p.lang = r.lang;
        // the project is named after the version it was set up with (in-20100213 -> in_20100213), else the program's folder
        p.name = project_name(p.version.empty() ? fs::to_text(workspace->project.filename()) : p.version);
        if (!out_root) p.root = workspace->root / (fs::to_text(workspace->project.filename()) + "-converted");
        p.project = p.root / p.name;
    } else if (stdfs::is_directory(p.input, ec)) {
        const console::project_scan::Resolved r = console::project_scan::resolve(p.input, recogniser.scan);
        p.java_src = r.java_src;
        p.jar = r.jar;
        p.resources = r.resources;
        p.lang = r.lang;
        if (r.jar || r.resources) p.kind = SourceKind::GameFolder;
        else if (r.java_src) p.kind = SourceKind::JavaTree;
        if (p.kind == SourceKind::GameFolder && !p.java_src && p.jar) p.version = version_of(fs::to_text(p.jar->stem()));
        if (p.kind == SourceKind::Unknown) p.problem = "this folder holds no Java source, no game jar and no game resources";
        else if (!p.java_src && p.version.empty())
            p.problem = std::format("this game folder has no Java source, and its jar's name does not say which {} version to decompile", program);
    } else if (stdfs::is_regular_file(p.input, ec) && pt_is_jar(p.input)) {
        JarCounts counts;
        try {
            counts = count_jar(p.input);
        } catch (const std::exception& e) {
            p.problem = std::format("this file cannot be read as a jar: {}", e.what());
            return p;
        }
        if (counts.java > 0) {
            p.kind = SourceKind::SourceJar;
        } else if (counts.classes > 0) {
            p.kind = SourceKind::ClassJar;
            p.jar = p.input;
            p.version = version_of(stem);
            // a jar inside a decompiled game folder: that folder's source, sounds and language file come with it
            const console::project_scan::Resolved r = console::project_scan::resolve(p.input.parent_path(), recogniser.scan);
            if (r.jar || r.resources) {
                p.resources = r.resources;
                p.lang = r.lang;
                if (r.java_src) p.java_src = r.java_src;
            }
            if (!p.java_src && p.version.empty())
                p.problem = std::format("this jar holds compiled classes only and its name does not say which {} version it is; "
                                        "drop the decompiled game folder, a source folder, or a jar named after its version (a1.2.6.jar)", program);
        } else {
            p.problem = "this jar holds neither Java source nor classes";
        }
    } else {
        p.problem = stdfs::exists(p.input, ec) ? "drop a .jar, a decompiled game folder or a Java source folder" : "there is no such file or folder";
    }
    if (!p.problem.empty()) return p;

    // the steps, in plain words
    if (p.kind == SourceKind::SourceJar) p.steps.push_back("Unpack the Java source");
    if (!p.java_src && !p.version.empty() && p.kind != SourceKind::SourceJar && recogniser.decompile_step) p.steps.push_back(recogniser.decompile_step(p.version));
    p.steps.push_back(std::format("Convert the Java to C++ for {}", platform_title(platform)));
    if (platform == Platform::Xbox360) p.steps.push_back("Write the platform config and the Visual Studio solution");
    if (p.jar) p.steps.push_back("Copy the game's textures and resources into Content");
    if (platform == Platform::Xbox360) {
        if (p.resources) p.steps.push_back("Make the XACT audio banks");
        p.steps.push_back("Map the achievements");
        p.steps.push_back("Build the solution (when MSBuild is set up)");
    } else {
        p.steps.push_back("Build it with CMake (when CMake is installed)");
    }
    return p;
}

}  // namespace cb::java::port
