// sdk/translate.cpp -- translate.h over translate's capability tables and translate_file::run (the judges' own steps, on one file).
#include <atomic>
#include <cstddef>
#include <format>
#include <memory>
#include <string>
#include <system_error>
#include <vector>

#include "base/config.hpp"
#include "cb/translate.h"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/text.hpp"
#include "sdk/runtime.hpp"
#include "translate/capability.hpp"
#include "verify/translate/translate_file.hpp"

struct cb_translation {
    cb::translate::translate_file::Result result;
    std::vector<std::string> files;
    std::vector<const char*> file_pointers;
};

namespace cb::sdk_impl {
namespace {

namespace cap = translate::capability;
namespace tf = translate::translate_file;
namespace stdfs = std::filesystem;

std::string joined(const std::vector<std::string>& words) {
    std::string out;
    for (const std::string& w : words) out += (out.empty() ? "" : " ") + w;
    return out;
}

// The tables as records, made once (the strings are kept beside them).
struct LanguageTable {
    std::vector<std::string> extensions;
    std::vector<cb_language> records;
    LanguageTable() {
        const std::vector<cap::Language>& all = cap::languages();
        extensions.reserve(all.size());
        for (const cap::Language& l : all) extensions.push_back(joined(l.extensions));
        for (std::size_t i = 0; i < all.size(); ++i)
            records.push_back(cb_language{all[i].id.c_str(), all[i].name.c_str(), extensions[i].c_str(), all[i].extensions.empty() ? 0u : 1u, all[i].back_end ? 1u : 0u});
    }
};

struct PathTable {
    std::vector<std::string> needs;
    std::vector<cb_translate_path> records;
    PathTable() {
        const std::vector<cap::Path>& all = cap::paths();
        needs.reserve(all.size());
        for (const cap::Path& p : all) needs.push_back(joined(p.needs));
        for (std::size_t i = 0; i < all.size(); ++i) records.push_back(cb_translate_path{all[i].from.c_str(), all[i].to.c_str(), all[i].proof.c_str(), needs[i].c_str()});
    }
};

// What the observer throws to stop a run (not an Error: nothing in the judges catches it).
struct TranslateStopped {};

std::atomic<std::uint64_t> translate_runs{0};

}  // namespace
}  // namespace cb::sdk_impl

using namespace cb::sdk_impl;

extern "C" {

const cb_language* cb_language_list(size_t* count) {
    static const LanguageTable table;
    if (count != nullptr) *count = table.records.size();
    return table.records.data();
}

const cb_translate_path* cb_translate_path_list(size_t* count) {
    static const PathTable table;
    if (count != nullptr) *count = table.records.size();
    return table.records.data();
}

cb_status cb_file_translate(const char* input, const char* to, const char* out_dir, const cb_translate_options* options, cb_translation** out) {
    if (out != nullptr) *out = nullptr;
    return guarded("cb_file_translate", [&]() -> cb_status {
        constexpr std::string_view call = "cb_file_translate";
        if (const cb_status s = require_init(call); s != CB_OK) return s;
        if (input == nullptr || to == nullptr || out_dir == nullptr || out == nullptr)
            return fail(CB_ERROR_INVALID_ARGUMENT, call, "the input, the language to write, the out folder or the out pointer is NULL");
        if (options != nullptr && options->struct_size != sizeof(cb_translate_options))
            return fail(CB_ERROR_INVALID_ARGUMENT, call,
                        std::format("options.struct_size is {}, this library takes {}: make the options with CB_TRANSLATE_OPTIONS_INIT", options->struct_size,
                                    sizeof(cb_translate_options)));
        const cb_work* given = options != nullptr ? options->work : nullptr;
        if (const cb_status s = Work::check(call, given); s != CB_OK) return s;
        const stdfs::path file = cb::fs::from_text(input);
        std::error_code ec;
        if (!stdfs::is_regular_file(file, ec)) return fail(CB_ERROR_NOT_FOUND, call, std::format("{} is not a file", input));
        std::string from;
        if (options != nullptr && options->from != nullptr) {
            if (cap::find_language(cb::text::lower(options->from)) == nullptr)
                return fail(CB_ERROR_INVALID_ARGUMENT, call, std::format("\"{}\" is not a language (cb_language_list names them)", options->from));
            from = cb::text::lower(options->from);
        } else if (const cap::Language* l = cap::language_of_file(file)) {
            from = l->id;
        } else {
            return fail(CB_ERROR_UNSUPPORTED, call,
                        std::format("{}: no front end reads files named so (options.from names the language; cb_language_list gives the extensions)", input));
        }
        const cap::Path* path = cap::find_path(from, cb::text::lower(to));
        if (path == nullptr)
            return fail(CB_ERROR_UNSUPPORTED, call, std::format("no translation from {} to {} is wired (cb_translate_path_list names those that are)", from, to));
        if (const std::string missing = cap::missing_tool(*path); !missing.empty())
            return fail(CB_ERROR_NOT_FOUND, call, std::format("translating {} to {} needs {}, which is not on this computer", from, path->to, missing));
        Work work(given);
        if (work.stopped()) return work.cancelled(call, "nothing was started");
        cb::translate::judge_cs_cpp::Environment environment{.config = cb::config::Config::load(data_root()), .observer = {}};
        if (given != nullptr) {
            environment.observer.translating = [&work](std::uint64_t done, std::uint64_t total, std::string_view) {
                if (work.tell("translate", done, total)) throw TranslateStopped{};
            };
            environment.observer.checking = [&work](std::uint64_t done, std::uint64_t total, std::string_view) {
                if (work.tell("check", done, total)) throw TranslateStopped{};
            };
        }
        const stdfs::path scratch = state_dir() / "translate" / std::format("run-{}-{}", cb::text::lower(cb::fs::to_text(file.stem())), ++translate_runs);
        struct Removed {
            stdfs::path p;
            ~Removed() {
                std::error_code e;
                stdfs::remove_all(p, e);
            }
        } removed{scratch};
        auto made = std::make_unique<cb_translation>();
        try {
            made->result = tf::run(*path, file, cb::fs::from_text(out_dir), scratch, environment);
        } catch (const TranslateStopped&) {
            return work.cancelled(call, "nothing was written into the out folder");
        }
        for (const stdfs::path& f : made->result.files) made->files.push_back(cb::fs::to_text(f.generic_wstring()));
        for (const std::string& f : made->files) made->file_pointers.push_back(f.c_str());
        *out = made.release();
        return CB_OK;
    });
}

cb_translation_verdict_kind cb_translation_verdict(const cb_translation* translation) {
    if (translation == nullptr) return CB_TRANSLATION_REFUSED;
    switch (translation->result.verdict) {
        case tf::Verdict::Agrees: return CB_TRANSLATION_AGREES;
        case tf::Verdict::Refused: return CB_TRANSLATION_REFUSED;
        case tf::Verdict::BadInput: return CB_TRANSLATION_BAD_INPUT;
        case tf::Verdict::CompileFailed: return CB_TRANSLATION_COMPILE_FAILED;
        case tf::Verdict::Differs: return CB_TRANSLATION_DIFFERS;
    }
    return CB_TRANSLATION_REFUSED;
}

const char* cb_translation_detail(const cb_translation* translation) { return translation == nullptr ? "" : translation->result.detail.c_str(); }

const char* cb_translation_checked(const cb_translation* translation) { return translation == nullptr ? "" : translation->result.checked.c_str(); }

const char* const* cb_translation_files(const cb_translation* translation, size_t* count) {
    if (count != nullptr) *count = translation == nullptr ? 0 : translation->file_pointers.size();
    return translation == nullptr || translation->file_pointers.empty() ? nullptr : translation->file_pointers.data();
}

void cb_translation_free(cb_translation* translation) { delete translation; }

}  // extern "C"
