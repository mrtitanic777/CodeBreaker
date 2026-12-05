// cb-unity: alone (helpers named for what they do here)
#include "formats/cab_command.hpp"

#include <algorithm>
#include <filesystem>
#include <format>
#include <optional>
#include <vector>

#include "core/bytes.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/log.hpp"
#include "core/text.hpp"
#include "formats/cab.hpp"

namespace cb::formats::cab {

namespace {

// The files a cabinet is made from: a file under its own name; a folder's files, folder by folder and name by name,
// under their paths inside it (backslash-separated).
struct GatheredFile {
    std::string name;
    Bytes data;
};
std::vector<GatheredFile> gather(std::span<const std::string> paths) {
    std::vector<GatheredFile> files;
    for (const std::string& given : paths) {
        const std::filesystem::path root = fs::from_text(given);
        if (!std::filesystem::is_directory(root)) {
            files.push_back({fs::to_text(root.filename()), fs::read_file(root)});
            continue;
        }
        std::vector<std::pair<std::string, std::filesystem::path>> found;   // (folder, file)
        for (const auto& entry : std::filesystem::recursive_directory_iterator(root))
            if (entry.is_regular_file()) found.emplace_back(fs::to_text(entry.path().parent_path()), entry.path());
        std::sort(found.begin(), found.end(), [](const auto& a, const auto& b) {
            return a.first != b.first ? a.first < b.first : fs::to_text(a.second.filename()) < fs::to_text(b.second.filename());
        });
        for (const auto& [folder, file] : found) {
            std::string name = fs::to_text(std::filesystem::relative(file, root));
            std::replace(name.begin(), name.end(), '/', '\\');
            files.push_back({std::move(name), fs::read_file(file)});
        }
    }
    return files;
}

constexpr std::string_view kUsage =
    "usage: codebreaker cab list <file.cab>\n"
    "       codebreaker cab extract <file.cab> <outdir> [names...]\n"
    "       codebreaker cab create <out.cab> <file-or-folder>... [--store]\n"
    "       codebreaker cab <file.cab | folder>      (a cabinet is extracted beside it; a folder becomes <folder>.cab beside it)\n";

}  // namespace

int run_command(std::span<const std::string> argv) {
    if (argv.size() == 1 && (argv[0] == "--help" || argv[0] == "-h")) {
        out_text(kUsage);
        return kExitOk;
    }
    const bool store = std::find(argv.begin(), argv.end(), "--store") != argv.end();
    std::vector<std::string> args;
    for (const std::string& a : argv)
        if (a != "--store") args.push_back(a);
    try {
        if (args.size() == 2 && args[0] == "list") {
            const cab::Cabinet c = cab::read(fs::from_text(args[1]));
            std::string folders;
            for (const cab::FolderEntry& f : c.folders) folders += (folders.empty() ? "" : ", ") + f.compression();
            out("{}: set {}, cabinet {}, {} bytes, folders: {}\n", fs::to_text(fs::from_text(args[1]).filename()), c.set_id,
                c.index, c.size, folders.empty() ? "none" : folders);
            if (c.prev && !c.prev->cabinet.empty()) out("  prev cabinet: {}\n", c.prev->cabinet);
            if (c.next && !c.next->cabinet.empty()) out("  next cabinet: {}\n", c.next->cabinet);
            std::uint64_t total = 0;
            for (const cab::FileEntry& e : c.files) {
                std::string_view mark;
                if (e.folder == cab::kFromPrev) mark = "  (from previous cabinet)";
                else if (e.folder == cab::kToNext) mark = "  (into next cabinet)";
                else if (e.folder == cab::kPrevAndNext) mark = "  (from previous, into next)";
                out("{:>10}  {:04}-{:02}-{:02}  {:<8} {}{}\n", e.size, 1980 + (e.date >> 9), (e.date >> 5) & 15, e.date & 31,
                    c.compression_of(e), e.name, mark);
                total += e.size;
            }
            out("{} files, {} bytes\n", c.files.size(), total);
            return kExitOk;
        }
        if (args.size() >= 3 && args[0] == "extract") {
            std::optional<std::vector<std::string>> names;
            if (args.size() > 3) names = std::vector<std::string>(args.begin() + 3, args.end());
            const std::vector<cab::Extracted> done = cab::extract(fs::from_text(args[1]), fs::from_text(args[2]), names);
            std::vector<std::string> got;
            for (const cab::Extracted& d : done) got.push_back(text::lower(d.name));
            bool missing = false;
            for (std::size_t i = 3; i < args.size(); ++i)
                if (std::find(got.begin(), got.end(), text::lower(args[i])) == got.end()) {
                    flush_out();
                    err("not in the cabinet: {}\n", args[i]);
                    missing = true;
                }
            out("extracted {} files to {}\n", done.size(), args[2]);
            return missing ? kExitFailed : kExitOk;
        }
        if (args.size() == 1 && args[0] != "list" && args[0] != "extract" && args[0] != "create") {   // the one-input form: whichever way it goes
            const std::filesystem::path in = std::filesystem::absolute(fs::from_text(args[0])).lexically_normal();
            if (std::filesystem::is_directory(in)) {
                const std::filesystem::path target = in.parent_path() / (fs::to_text(in.filename()) + ".cab");
                const std::vector<GatheredFile> gathered = gather(std::span(args));
                std::vector<cab::SourceFile> files;
                for (const GatheredFile& g : gathered) files.push_back({g.name, ByteView(g.data)});
                cab::WriteOptions options;
                options.compression = store ? cab::Compression::None : cab::Compression::MsZip;
                const std::uint64_t size = cab::write(files, target, options);
                out("wrote {}: {} files, {} bytes\n", fs::to_text(target), files.size(), size);
                out("Output: {}\n", fs::to_text(target.parent_path()));
                return kExitOk;
            }
            if (std::filesystem::is_regular_file(in)) {
                const std::filesystem::path target = in.parent_path() / fs::to_text(in.stem());
                const std::vector<cab::Extracted> done = cab::extract(in, target, std::nullopt);
                out("extracted {} files to {}\n", done.size(), fs::to_text(target));
                out("Output: {}\n", fs::to_text(target));
                return kExitOk;
            }
            flush_out();
            err("cab: no such file or folder: {}\n", args[0]);
            return kExitFailed;
        }
        if (args.size() >= 3 && args[0] == "create") {
            const std::vector<GatheredFile> gathered = gather(std::span(args).subspan(2));
            std::vector<cab::SourceFile> files;
            for (const GatheredFile& g : gathered) files.push_back({g.name, ByteView(g.data)});
            cab::WriteOptions options;
            options.compression = store ? cab::Compression::None : cab::Compression::MsZip;
            const std::uint64_t size = cab::write(files, fs::from_text(args[1]), options);
            out("wrote {}: {} files, {} bytes\n", args[1], files.size(), size);
            return kExitOk;
        }
    } catch (const Error& problem) {
        flush_out();
        err("cab: {}\n", problem.what());
        return kExitFailed;
    }
    err_text(kUsage);
    return kExitUsage;
}

}  // namespace cb::formats::cab
