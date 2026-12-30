// build/x86masm/files.h -- the files of a run. Names mean what they mean in the run's folder (build/tool_folder.hpp), and a file may be one
// the caller holds in memory (build/tool_files.hpp).
#pragma once

#include <string>
#include <string_view>

#include "build/x86masm/base.h"

namespace cb_wasm {

inline constexpr char DIR_SEP = '\\';
inline constexpr char PATH_LIST_SEP = ';';
inline bool is_path_end(char c) { return c == '\\' || c == '/' || c == ':'; }

// A source file, read whole.
class SourceFile {
public:
    explicit SourceFile(std::string text) : text_(std::move(text)) {}
    int next() { return at_ < text_.size() ? static_cast<unsigned char>(text_[at_++]) : EOF; }
    void to_beginning() { at_ = 0; }
    void to_end() { at_ = text_.size(); }

private:
    std::string text_;
    std::size_t at_ = 0;
};

SourceFile* open_source(const char* name);   // (null: there is none)
void close_source(SourceFile* file);
bool write_file(const std::string& name, std::string_view bytes);
void remove_file(const std::string& name);
std::string full_name(const char* name);
std::time_t changed_at(const std::string& name);   // (0: there is none)

struct FileName {
    std::string drive;
    std::string folder;   // (with the separator at its end)
    std::string name;
    std::string extension;   // (with its point)
};
FileName file_name(std::string_view text);
std::string joined(const FileName& name);

}  // namespace cb_wasm
