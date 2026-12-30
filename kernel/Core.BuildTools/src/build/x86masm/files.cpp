// build/x86masm/files.cpp -- see files.h.
#include "build/x86masm/files.h"

#include <filesystem>
#include <memory>
#include <system_error>
#include <vector>

#include <sys/stat.h>

#include "build/tool_files.hpp"
#include "build/tool_folder.hpp"
#include "build/x86masm/run.h"

namespace cb_wasm {

namespace tool_files = cb::build::tool_files;
namespace tool_folder = cb::build::tool_folder;

namespace {

struct Open {
    std::vector<std::unique_ptr<SourceFile>> files;
};

}  // namespace

SourceFile* open_source(const char* name) {
    const std::string whole = tool_folder::resolve(name);
    std::string text;
    if (const std::string_view* const given = tool_files::find(whole)) {
        text = *given;
    } else {
        std::FILE* const file = std::fopen(whole.c_str(), "rb");
        if (file == nullptr) return nullptr;
        char block[4096];
        for (std::size_t n; (n = std::fread(block, 1, sizeof block, file)) != 0;) text.append(block, n);
        const bool bad = std::ferror(file) != 0;   // (a folder, on some systems)
        std::fclose(file);
        if (bad) return nullptr;
    }
    std::vector<std::unique_ptr<SourceFile>>& files = Run::part<Open>().files;
    files.push_back(std::make_unique<SourceFile>(std::move(text)));
    return files.back().get();
}

void close_source(SourceFile* file) {
    std::erase_if(Run::part<Open>().files, [&](const std::unique_ptr<SourceFile>& one) { return one.get() == file; });
}

bool write_file(const std::string& name, std::string_view bytes) {
    const std::string whole = tool_folder::resolve(name.c_str());
    if (tool_files::Table* const table = tool_files::slot(); table != nullptr && table->keeps_made) {
        table->made[whole] = bytes;
        return true;
    }
    std::FILE* const file = std::fopen(whole.c_str(), "wb");
    if (file == nullptr) return false;
    const bool written = std::fwrite(bytes.data(), 1, bytes.size(), file) == bytes.size();
    return std::fclose(file) == 0 && written;
}

void remove_file(const std::string& name) { std::remove(tool_folder::resolve(name.c_str()).c_str()); }

std::string full_name(const char* name) {
    std::error_code ec;
    const std::filesystem::path whole = std::filesystem::absolute(tool_folder::resolve(name), ec);
    return ec ? std::string(name) : whole.lexically_normal().make_preferred().string();
}

std::time_t changed_at(const std::string& name) {
    struct stat found;
    return stat(tool_folder::resolve(name.c_str()).c_str(), &found) == 0 ? found.st_mtime : 0;
}

FileName file_name(std::string_view text) {
    FileName out;
    if (text.size() > 1 && text[1] == ':') {
        out.drive = text.substr(0, 2);
        text.remove_prefix(2);
    }
    if (const std::size_t end = text.find_last_of("\\/"); end != std::string_view::npos) {
        out.folder = text.substr(0, end + 1);
        text.remove_prefix(end + 1);
    }
    const std::size_t point = text.rfind('.');
    out.name = text.substr(0, point);
    if (point != std::string_view::npos) out.extension = text.substr(point);
    return out;
}

std::string joined(const FileName& name) {
    std::string out = name.drive + name.folder;
    if (!name.folder.empty() && !is_path_end(out.back())) out += DIR_SEP;
    out += name.name;
    if (!name.extension.empty() && name.extension.front() != '.') out += '.';
    return out + name.extension;
}

}  // namespace cb_wasm
