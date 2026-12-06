// xna/buildable.cpp -- see buildable.hpp.
#include "xna/buildable.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdlib>
#include <format>
#include <regex>
#include <set>

#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/process.hpp"
#include "core/text.hpp"
#include "core/tools.hpp"
#include "dotnet/decompiler/metadata/metadata_file.hpp"
#include "dotnet/decompiler/metadata/resource.hpp"
#include "formats/deflate.hpp"

namespace cb::xna::buildable {

namespace stdfs = std::filesystem;
namespace dmeta = cb::dotnet::decompiler::metadata;
namespace srm = cb::dotnet::metadata;

namespace {

constexpr std::string_view kCosturaPrefix = "costura.";
constexpr std::string_view kCompressed = ".compressed";
constexpr std::string_view kBinaryMime = "application/x-microsoft.net.object.binary.base64";
// A BinaryFormatter stream begins with its header record: 00 01 00 00 00 FF FF FF FF.
constexpr std::array<std::uint8_t, 9> kBinaryFormatterHeader = {0x00, 0x01, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0xFF, 0xFF};

std::string bd_lower(std::string s) {
    std::ranges::transform(s, s.begin(), [](unsigned char c) { return static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c); });
    return s;
}

Bytes bd_from_base64(std::string_view text) {
    Bytes out;
    out.reserve(text.size() * 3 / 4);
    std::uint32_t acc = 0;
    int bits = 0;
    for (const char c : text) {
        int v;
        if (c >= 'A' && c <= 'Z') v = c - 'A';
        else if (c >= 'a' && c <= 'z') v = c - 'a' + 26;
        else if (c >= '0' && c <= '9') v = c - '0' + 52;
        else if (c == '+') v = 62;
        else if (c == '/') v = 63;
        else continue;   // line breaks, padding
        acc = (acc << 6) | static_cast<std::uint32_t>(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<std::uint8_t>((acc >> bits) & 0xFF));
        }
    }
    return out;
}

// The name an assembly gives itself (its Assembly row), or nothing when the bytes are not one.
std::optional<std::string> bd_assembly_name(const stdfs::path& file_name, Bytes image) {
    try {
        const std::shared_ptr<dmeta::PEFile> pe = dmeta::PEFile::from_bytes(file_name, std::move(image));
        return pe->name();
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

// Is the resource name a satellite (costura.<culture>.<name>.resources.dll...)?
bool bd_satellite(std::string_view inner) { return inner.find(".resources.dll") != std::string_view::npos; }

// The project file in `dir` (ILSpy writes exactly one).
stdfs::path bd_project(const stdfs::path& dir) {
    for (const stdfs::directory_entry& e : stdfs::directory_iterator(dir))
        if (e.is_regular_file() && bd_lower(fs::to_text(e.path().extension())) == ".csproj") return e.path();
    throw UsageError("no .csproj in " + fs::to_text(dir));
}

// ---- stream resources ----

std::size_t bd_stream_resources(const stdfs::path& project_dir) {
    static const std::regex data(R"re(<data name="([^"]+)" mimetype="application/x-microsoft\.net\.object\.binary\.base64">\s*<value>([^<]*)</value>\s*</data>)re");
    std::size_t moved = 0;
    for (const stdfs::directory_entry& e : stdfs::recursive_directory_iterator(project_dir)) {
        if (!e.is_regular_file() || bd_lower(fs::to_text(e.path().extension())) != ".resx") continue;
        const std::string text = fs::read_text(e.path());
        if (text.find(kBinaryMime) == std::string::npos) continue;
        std::string out;
        std::size_t last = 0, here = 0;
        for (std::sregex_iterator it(text.begin(), text.end(), data), end; it != end; ++it) {
            const std::smatch& m = *it;
            Bytes raw = bd_from_base64(m[2].str());
            const bool serialized = raw.size() >= kBinaryFormatterHeader.size() && std::equal(kBinaryFormatterHeader.begin(), kBinaryFormatterHeader.end(), raw.begin());
            if (serialized) continue;
            const std::string name = m[1].str();
            const bool wav = raw.size() >= 4 && raw[0] == 'R' && raw[1] == 'I' && raw[2] == 'F' && raw[3] == 'F';
            const std::string file = "Resources/" + name + (wav ? ".wav" : ".bin");
            if (!fs::is_plain_name(name)) continue;   // a name that is not a plain file name stays as it was
            fs::make_dirs(project_dir / "Resources");
            fs::write_file(project_dir / fs::from_text(file), raw);
            here = static_cast<std::size_t>(m.position(0));
            out.append(text, last, here - last);
            out += std::format(R"(<data name="{}" type="System.Resources.ResXFileRef, System.Windows.Forms"><value>Resources\{}{};System.IO.MemoryStream, mscorlib</value></data>)",
                               name, name, wav ? ".wav" : ".bin");
            last = here + static_cast<std::size_t>(m.length(0));
            ++moved;
        }
        if (last == 0) continue;
        out.append(text, last, std::string::npos);
        fs::write_text(e.path(), out);
    }
    return moved;
}

// ---- the project file ----

// The assemblies a .NET Framework project gets without naming them.
bool bd_implicit(std::string_view lower) {
    return lower == "mscorlib" || lower == "system" || lower == "netstandard" || lower == "system.core" || lower.starts_with("system.runtime");
}

}  // namespace

std::vector<stdfs::path> unpack_costura(const stdfs::path& assembly, const stdfs::path& dir) {
    std::vector<stdfs::path> written;
    const std::shared_ptr<dmeta::PEFile> pe = dmeta::PEFile::open(assembly);
    for (const std::unique_ptr<dmeta::Resource>& r : dmeta::get_resources(*pe)) {
        const std::string name = bd_lower(r->name());
        if (!name.starts_with(kCosturaPrefix)) continue;
        std::string_view inner = std::string_view(name).substr(kCosturaPrefix.size());
        const bool compressed = inner.ends_with(kCompressed);
        if (compressed) inner.remove_suffix(kCompressed.size());
        if (!inner.ends_with(".dll") || bd_satellite(inner)) continue;
        const std::optional<ByteView> stream = r->try_open_stream();
        if (!stream) continue;
        Bytes image;
        if (compressed) {
            formats::deflate::Inflated inflated = formats::deflate::inflate_all(*stream, formats::deflate::Wrap::raw);
            if (inflated.status != formats::deflate::Status::end)
                throw FormatError("costura", 0, std::format("{} does not inflate: {}", r->name(), inflated.message));
            image = std::move(inflated.data);
        } else {
            image.assign(stream->begin(), stream->end());
        }
        const std::optional<std::string> own = bd_assembly_name(fs::from_text(std::string(inner)), image);
        if (!own || !fs::is_plain_name(*own)) continue;
        fs::make_dirs(dir);
        const stdfs::path file = dir / fs::from_text(*own + ".dll");
        fs::write_file(file, image);
        written.push_back(file);
    }
    return written;
}

Changes make_buildable(const stdfs::path& project_dir, const stdfs::path& assembly) {
    Changes changes;
    changes.stream_resources = bd_stream_resources(project_dir);

    const stdfs::path project = bd_project(project_dir);
    std::string text = fs::read_text(project);
    static constexpr std::string_view kOldSdk = R"(Sdk="Microsoft.NET.Sdk.WindowsDesktop")";
    if (const std::size_t at = text.find(kOldSdk); at != std::string::npos) {
        text.replace(at, kOldSdk.size(), R"(Sdk="Microsoft.NET.Sdk")");
        changes.sdk_renamed = true;
    }

    // What the project already refers to.
    std::set<std::string> named;
    static const std::regex reference(R"re(<Reference Include="([^"]+)")re");
    for (std::sregex_iterator it(text.begin(), text.end(), reference), end; it != end; ++it) named.insert(bd_lower((*it)[1].str()));

    // The unpacked assemblies: a HintPath for each the project names, so the project builds where it lies.
    const stdfs::path refs = project_dir / kReferencesFolder;
    std::set<std::string> unpacked;
    if (stdfs::is_directory(refs))
        for (const stdfs::directory_entry& e : stdfs::directory_iterator(refs))
            if (e.is_regular_file() && bd_lower(fs::to_text(e.path().extension())) == ".dll") unpacked.insert(fs::to_text(e.path().stem()));
    for (const std::string& name : unpacked) {
        const std::string bare = std::format(R"(<Reference Include="{}" />)", name);
        if (const std::size_t at = text.find(bare); at != std::string::npos) {
            text.replace(at, bare.size(), std::format(R"(<Reference Include="{}"><HintPath>{}\{}.dll</HintPath></Reference>)", name, kReferencesFolder, name));
            ++changes.hint_paths;
        }
    }

    // The assemblies the program refers to that the project leaves out (ILSpy leaves out WPF's in a WinForms program), for the Framework only:
    // a .NET (Core) project gets its framework whole.
    if (text.find("<TargetFramework>net4") != std::string::npos || text.find("<TargetFramework>net3") != std::string::npos ||
        text.find("<TargetFramework>net2") != std::string::npos) {
        const std::shared_ptr<dmeta::PEFile> pe = dmeta::PEFile::open(assembly);
        const srm::MetadataReader& md = pe->metadata();
        std::string added;
        for (const srm::AssemblyReferenceHandle h : md.assembly_references()) {
            const std::string name(md.get_string(md.get_assembly_reference(h).name()));
            const std::string lower = bd_lower(name);
            if (named.contains(lower) || bd_implicit(lower)) continue;
            if (unpacked.contains(name))
                added += std::format("    <Reference Include=\"{}\"><HintPath>{}\\{}.dll</HintPath></Reference>\n", name, kReferencesFolder, name);
            else
                added += std::format("    <Reference Include=\"{}\" />\n", name);
            named.insert(lower);
            ++changes.references_added;
        }
        if (!added.empty()) {
            const std::size_t end = text.rfind("</Project>");
            if (end == std::string::npos) throw FormatError("csproj", 0, fs::to_text(project) + " has no </Project>");
            text.insert(end, "  <ItemGroup>\n" + added + "  </ItemGroup>\n");
        }
    }
    fs::write_text(project, text);
    return changes;
}

// ---- the build ----

namespace {

// The Framework's reference assemblies installed here, newest first: (version text "4.8", folder).
std::vector<std::pair<std::string, stdfs::path>> bd_framework_packs() {
    std::vector<std::pair<std::string, stdfs::path>> packs;
    const stdfs::path root = "C:/Program Files (x86)/Reference Assemblies/Microsoft/Framework/.NETFramework";
    std::error_code ec;
    for (const stdfs::directory_entry& e : stdfs::directory_iterator(root, ec)) {
        const std::string name = fs::to_text(e.path().filename());   // v4.8
        if (name.size() < 2 || name[0] != 'v' || !stdfs::exists(e.path() / "mscorlib.dll")) continue;
        packs.emplace_back(name.substr(1), e.path());
    }
    // newest first, by the numbers of the version ("4.8" after "4.7.2")
    const auto numbers = [](const std::string& v) {
        std::vector<int> n;
        for (const std::string_view part : text::split(v, '.')) n.push_back(std::atoi(std::string(part).c_str()));
        return n;
    };
    std::ranges::sort(packs, [&](const auto& a, const auto& b) { return numbers(b.first) < numbers(a.first); });
    return packs;
}

// "net452" -> "4.5.2"; nothing when it is not a Framework moniker.
std::optional<std::string> bd_framework_version(std::string_view tfm) {
    if (!tfm.starts_with("net") || tfm.size() < 5 || tfm.find('.') != std::string_view::npos) return std::nullopt;
    std::string v;
    for (const char c : tfm.substr(3)) {
        if (c < '0' || c > '9') return std::nullopt;
        if (!v.empty()) v += '.';
        v += c;
    }
    return v;
}

std::optional<stdfs::path> bd_resgen() {
    const stdfs::path sdks = "C:/Program Files (x86)/Microsoft SDKs/Windows";
    std::error_code ec;
    std::vector<stdfs::path> found;
    for (const stdfs::directory_entry& v : stdfs::directory_iterator(sdks, ec))
        for (const stdfs::directory_entry& t : stdfs::directory_iterator(v.path() / "bin", ec))
            if (stdfs::exists(t.path() / "ResGen.exe") && fs::to_text(t.path().filename()).starts_with("NETFX 4")) found.push_back(t.path() / "ResGen.exe");
    if (found.empty()) return std::nullopt;
    std::ranges::sort(found);
    return found.back();
}

// The types a module defines that a person wrote: top-level, not <Module>, not compiler-generated (a name with '<').
std::set<std::string> bd_types(const stdfs::path& assembly) {
    std::set<std::string> types;
    const std::shared_ptr<dmeta::PEFile> pe = dmeta::PEFile::open(assembly);
    const srm::MetadataReader& md = pe->metadata();
    for (const srm::TypeDefinitionHandle h : md.type_definitions()) {
        const srm::TypeDefinition t = md.get_type_definition(h);
        if (t.is_nested()) continue;
        const std::string name(md.get_string(t.name()));
        if (name == "<Module>" || name.find('<') != std::string::npos) continue;
        const std::string ns(md.get_string(t.namespace_()));
        types.insert(ns.empty() ? name : ns + "." + name);
    }
    return types;
}

constexpr const char* kResGenTargets = R"cbx(<Project>
  <!-- CodeBreaker's build check: the .resx compiled by the Framework's ResGen (the .NET SDK cannot embed non-string resources for the
       Framework without a package), embedded as they are. -->
  <Target Name="CbResGen" BeforeTargets="PrepareResourceNames" Condition="'$(CbResGen)' != ''">
    <ItemGroup>
      <CbResx Include="@(EmbeddedResource)" Condition="'%(Extension)' == '.resx'" />
    </ItemGroup>
    <MakeDir Directories="$(MSBuildThisFileDirectory)cbres" />
    <Exec Condition="'@(CbResx)' != ''" Command="&quot;$(CbResGen)&quot; /useSourcePath /compile @(CbResx->'&quot;%(FullPath)&quot;,&quot;$(MSBuildThisFileDirectory)cbres\%(Filename).resources&quot;', ' ')" StandardOutputImportance="low" />
    <Copy SourceFiles="@(CbResx->'$(MSBuildThisFileDirectory)cbres\%(Filename).resources')" DestinationFiles="@(CbResx->'$(MSBuildThisFileDirectory)cbres\%(Filename).res.bin')" />
    <ItemGroup>
      <EmbeddedResource Remove="@(CbResx)" />
      <EmbeddedResource Include="@(CbResx->'$(MSBuildThisFileDirectory)cbres\%(Filename).res.bin')" LogicalName="%(Filename).resources" Type="Non-Resx" WithCulture="false" />
    </ItemGroup>
  </Target>
</Project>
)cbx";

}  // namespace

std::optional<stdfs::path> find_dotnet() { return tools::on_path("dotnet"); }

Built build(const stdfs::path& project_dir_given, const stdfs::path& assembly, const stdfs::path& scratch_given, const std::optional<stdfs::path>& keep) {
    Built b;
    // absolute: dotnet runs inside the copy, where a relative path (convert's --out out) would name another place
    const stdfs::path project_dir = stdfs::absolute(project_dir_given), scratch = stdfs::absolute(scratch_given);
    const std::optional<stdfs::path> dotnet = find_dotnet();
    if (!dotnet) {
        b.why_not = "the .NET SDK (dotnet) is not on this computer";
        return b;
    }
    fs::remove_tree(scratch);
    const stdfs::path copy = scratch / "project";
    fs::copy_tree(project_dir, copy);
    struct Cleanup {
        stdfs::path dir;
        ~Cleanup() {
            try {
                fs::remove_tree(dir);
            } catch (const std::exception&) {   // a file the build still holds: left for the next run's remove_tree
            }
        }
    } cleanup{scratch};

    const stdfs::path project = bd_project(copy);
    std::string text = fs::read_text(project);
    // A Framework project whose reference assemblies are not installed: the newest installed Framework instead (the build proves the C#, not the target).
    static const std::regex tfm(R"re(<TargetFramework>([^<]+)</TargetFramework>)re");
    std::smatch m;
    std::vector<std::string> props = {"-p:AutomaticallyUseReferenceAssemblyPackages=false"};
    if (std::regex_search(text, m, tfm)) {
        if (const std::optional<std::string> version = bd_framework_version(m[1].str())) {
            const auto packs = bd_framework_packs();
            const bool installed = std::ranges::any_of(packs, [&](const auto& p) { return p.first == *version; });
            if (!installed) {
                if (packs.empty()) {
                    b.why_not = std::format("no .NET Framework reference assemblies are installed (the project targets {})", m[1].str());
                    return b;
                }
                std::string moniker = "net";
                for (const char c : packs.front().first) if (c != '.') moniker += c;
                text = std::regex_replace(text, tfm, "<TargetFramework>" + moniker + "</TargetFramework>", std::regex_constants::format_first_only);
                fs::write_text(project, text);
            }
            if (const std::optional<stdfs::path> resgen = bd_resgen()) {
                fs::write_text(copy / "Directory.Build.targets", kResGenTargets);
                props.push_back("-p:CbResGen=" + fs::to_text(*resgen));
            }
        }
    }
    fs::make_dirs(scratch / "feed");   // restore from an empty feed: nothing is downloaded
    std::vector<std::string> argv = {fs::to_text(*dotnet), "build", fs::to_text(project), "-c", "Release", "-nologo", "-v", "q",
                                     "--source", fs::to_text(scratch / "feed"), "-o", fs::to_text(scratch / "bin")};
    argv.insert(argv.end(), props.begin(), props.end());
    const process::ProcessResult r = process::run({.argv = argv, .cwd = copy, .err = process::Capture::Merge, .timeout = std::chrono::minutes(15)});
    const std::string log(r.out.begin(), r.out.end());
    if (r.exit_code != 0) {
        std::vector<std::string> errors;
        std::set<std::string> seen;
        for (const std::string_view line : text::lines(log))
            if (line.find(": error ") != std::string_view::npos && seen.insert(std::string(line)).second) errors.emplace_back(text::trim(line));
        b.errors = errors.size();
        std::string first;
        for (std::size_t i = 0; i < errors.size() && i < 3; ++i) first += "\n  " + errors[i].substr(0, 300);
        b.why_not = std::format("the build failed with {} error{}{}", errors.size(), errors.size() == 1 ? "" : "s", first);
        return b;
    }
    const stdfs::path rebuilt = scratch / "bin" / assembly.filename();
    if (!stdfs::exists(rebuilt)) {
        b.why_not = "the build wrote no " + fs::to_text(assembly.filename());
        return b;
    }
    b.built = true;
    const std::set<std::string> original = bd_types(assembly), made = bd_types(rebuilt);
    b.types_original = original.size();
    b.types_rebuilt = made.size();
    for (const std::string& t : original)
        if (!made.contains(t)) b.missing.push_back(t);
    if (keep) {
        fs::make_dirs(*keep);
        stdfs::copy_file(rebuilt, *keep / assembly.filename(), stdfs::copy_options::overwrite_existing);
        b.assembly = *keep / assembly.filename();
    }
    return b;
}

std::string summary(const Built& b) {
    if (!b.built) return "Not built: " + b.why_not + ".";
    std::string s = std::format("Built with the .NET SDK: {} of the original's {} types defined again", b.types_original - b.missing.size(), b.types_original);
    if (!b.missing.empty()) {
        s += " (missing:";
        for (std::size_t i = 0; i < b.missing.size() && i < 5; ++i) s += " " + b.missing[i];
        if (b.missing.size() > 5) s += std::format(" and {} more", b.missing.size() - 5);
        s += ")";
    }
    return s + ".";
}

}  // namespace cb::xna::buildable
