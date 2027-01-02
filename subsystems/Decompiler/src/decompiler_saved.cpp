// decompile/decompiler_saved.cpp -- a program's finished source saved, and given again while everything it was made from is as it was.
//
// The engine's answers are kept function by function (decompiler.cpp), so a program decompiled again costs no analysis; what is made of
// those answers -- the module's declarations, each function's C or C++, the files -- is most of what is left, and is saved here whole. What a
// saved source was made from is named in two places:
//
//   its key       the module's name and bytes, this program and its libraries, the engine and its language files, every setting that
//                 changes results, the C++ compiler that reads the text, and what the surroundings say they answer from
//                 (Environment::answers_from: the data folder, the corpus, the header folders, the names given to the program);
//   its facts     each piece of the knowledge base that was read while it was made (knowledge/reads.hpp), with the piece's digest. One
//                 that has another digest now is another source: it is made again.
//
// A run in which something was cut short (a function stopped by the clock or by memory, a compiler that did not run) is not saved: the
// next one may do better.
#include <algorithm>
#include <map>

#include "base/cache_codec.hpp"
#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/text.hpp"
#include "decompile/cpp_check.hpp"
#include "decompile/decompiler.hpp"
#include "knowledge/reads.hpp"

namespace cb::decompile::decompiler {
namespace {

constexpr std::string_view kSaved = "decompiled_source";

struct Saved {
    AsC source;
    std::vector<std::pair<std::string, std::string>> facts;   // (a piece of the knowledge base, its digest)
};

}  // namespace
}  // namespace cb::decompile::decompiler

template <>
struct cb::base::cache::Codec<cb::decompile::decompiler::Saved> {
    using Named = std::vector<std::pair<std::string, std::string>>;
    static constexpr std::uint32_t kSchema = 2;
    static void write(io::ByteWriter& w, const decompile::decompiler::Saved& v) {
        const decompile::decompiler::AsC& s = v.source;
        Codec<std::string>::write(w, s.text);
        Codec<Named>::write(w, s.files);
        for (const std::size_t n : {s.decompiled, s.found, s.library, s.written, s.kept_as_c, s.kept_raw}) w.u64(n);
        Codec<std::vector<std::string>>::write(w, s.omitted);
        Codec<Named>::write(w, s.class_files);
        w.u64(s.assembly.files.size());
        for (const auto& f : s.assembly.files) {
            Codec<std::string>::write(w, f.name);
            w.u64(f.spans.size());
            for (const auto& [at, size] : f.spans) w.u64(static_cast<std::uint64_t>(at)), w.u32(size);
        }
        w.u64(s.assembly.functions.size());
        for (const auto& [at, name] : s.assembly.functions) w.u64(static_cast<std::uint64_t>(at)), Codec<std::string>::write(w, name);
        w.u64(s.assembly.variables.size());
        for (const auto& [at, size, name] : s.assembly.variables) w.u64(static_cast<std::uint64_t>(at)), w.u32(size), Codec<std::string>::write(w, name);
        Codec<Named>::write(w, v.facts);
    }
    static decompile::decompiler::Saved read(io::ByteReader& r) {
        decompile::decompiler::Saved v;
        decompile::decompiler::AsC& s = v.source;
        s.text = Codec<std::string>::read(r);
        s.files = Codec<Named>::read(r);
        for (std::size_t* n : {&s.decompiled, &s.found, &s.library, &s.written, &s.kept_as_c, &s.kept_raw}) *n = static_cast<std::size_t>(r.u64());
        s.omitted = Codec<std::vector<std::string>>::read(r);
        s.class_files = Codec<Named>::read(r);
        for (std::uint64_t n = r.u64(); n > 0; --n) {
            auto& f = s.assembly.files.emplace_back();
            f.name = Codec<std::string>::read(r);
            for (std::uint64_t k = r.u64(); k > 0; --k) {
                const auto at = static_cast<decompile::decompiler::Va>(r.u64());
                f.spans.emplace_back(at, r.u32());
            }
        }
        for (std::uint64_t n = r.u64(); n > 0; --n) {
            const auto at = static_cast<decompile::decompiler::Va>(r.u64());
            s.assembly.functions.emplace(at, Codec<std::string>::read(r));
        }
        for (std::uint64_t n = r.u64(); n > 0; --n) {
            const auto at = static_cast<decompile::decompiler::Va>(r.u64());
            const std::uint32_t size = r.u32();
            s.assembly.variables.emplace_back(at, size, Codec<std::string>::read(r));
        }
        v.facts = Codec<Named>::read(r);
        return v;
    }
};

namespace cb::decompile::decompiler {
namespace {

// This program: itself and the libraries beside it, each by its name, size and time.
std::string this_program() {
    static const std::string id = [] {
        const std::filesystem::path self = fs::executable_path();
        std::vector<std::string> parts{base::cache::tool_id(self)};
        std::error_code ec;
        for (const auto& file : std::filesystem::directory_iterator(self.parent_path(), ec)) {
            const std::string extension = text::lower(fs::to_text(file.path().extension()));
            if (extension == ".dll" || extension == ".so") parts.push_back(base::cache::tool_id(file.path()));
        }
        std::sort(parts.begin() + 1, parts.end());
        return base::cache::key({parts});
    }();
    return id;
}

// Every environment variable that is set and changes results, or names a tool or a folder.
std::vector<std::string> settings_in_force() {
    std::vector<std::string> out;
    for (const env::Variable& v : env::variables()) {
        if (v.effect != env::Effect::results && v.effect != env::Effect::where) continue;
        if (v.name.ends_with('*') || v.name.find('<') != std::string_view::npos) continue;   // (a family: what it sets is in the settings the surroundings name)
        if (const std::optional<std::string> value = env::get(v.name)) out.push_back(std::string(v.name) + "=" + *value);
    }
    return out;
}

}  // namespace

AsC Decompiler::as_c(const std::filesystem::path& module) {
    declare_kinds();
    base::cache::Cache* cache = context_.cache;
    std::error_code ec;
    const auto make = [&] {
        AsC made = make_c(module);
        let_trees_go();
        return made;
    };
    if (cache == nullptr || cache->config().disabled || !std::filesystem::is_regular_file(module, ec)) return make();
    const auto key_of_now = [&]() -> std::optional<std::string> {
        const std::optional<std::string> surroundings = context_.environment->answers_from(module);
        if (!surroundings) return std::nullopt;
        const Policy& p = context_.policy;
        return base::cache::key({kRevision, this_program(), program_named(), language_stamp(), fs::to_text(module.filename()), cache->tool_bytes_id(module),
                                 context_.settings.struct_recovery, context_.settings.threads, p.frame16, p.asm_blocks, p.c_from_l2, p.l2_requested, std::vector<std::string>(assembly_apart_.begin(), assembly_apart_.end()),
                                 settings_in_force(), cpp_check::compiler_identity(true), cpp_check::compiler_identity(false), *surroundings});
    };
    const std::optional<std::string> key = key_of_now();
    if (!key) return make();
    if (std::optional<Saved> saved = cache->value<Saved>(kSaved, *key)) {
        std::vector<knowledge::Read> reads;
        const bool holds = std::all_of(saved->facts.begin(), saved->facts.end(), [&](const auto& fact) {
            const std::optional<knowledge::Read> read = knowledge::Read::parse(fact.first);
            if (!read || context_.environment->digest(*read) != fact.second) return false;
            reads.push_back(*read);
            return true;
        });
        if (holds) {
            knowledge::merge_reads(reads);   // (whoever asked is made from them too)
            return std::move(saved->source);
        }
    }
    cut_short_ = false;
    Saved made;
    std::vector<knowledge::Read> reads;
    {
        const knowledge::Recording recording;
        made.source = make();
        reads = recording.reads()->sorted();
    }
    knowledge::merge_reads(reads);
    if (cut_short_ || key_of_now() != key) return std::move(made.source);   // (or something it is made from changed meanwhile)
    for (const knowledge::Read& read : reads) made.facts.emplace_back(read.text(), context_.environment->digest(read));
    cache->keep(kSaved, *key, made);
    return std::move(made.source);
}

}  // namespace cb::decompile::decompiler
