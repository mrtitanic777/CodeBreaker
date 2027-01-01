// java/projects/minecraft/jar.hpp -- a Minecraft version decompiled to Java source, natively.
//
// The preparation the original tool used to do (download the version, remap its classes with its mappings, fix them up, patch the source) is CodeBreaker's
// own (java/projects/minecraft/prep), and the decompiler is CodeBreaker's Fernflower (java/decompiler): no Java and no outside tooling. The workspace has the
// usual layout (<workspace>/minecraft/src, <workspace>/minecraft_server/src ...), so what read it before reads it still.
//
//     fs::path src = jar::decompile("a1.2.6", workspace, {.gl_constants = names, .on_output = show});
#pragma once

#include <cstddef>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

#include "core/error.hpp"

namespace cb::java::projects::minecraft::jar {

// Why a decompile could not be done: a version the list does not know, a download or a step that failed, or a run that produced no source. The
// message says which and is meant to be shown to the user.
class DecompileError : public Error {
public:
    using Error::Error;
    CB_ERROR_BOILERPLATE(DecompileError)
};

// Called with each progress line (the commands run, the backend's own output, the summary).
using OutputFn = std::function<void(std::string_view line)>;

// Locate the decompiled source directory under `workspace`: the directory named `src` holding the most `.java`
// files (the first found, in name order, when two tie); nullopt when no `src` holds any.
std::optional<std::filesystem::path> find_src(const std::filesystem::path& workspace);

struct DecompileOptions {
    std::filesystem::path gl_constants;          // the GL constants' names (config/java/projects/minecraft/gl_constants.json); none: not named
    OutputFn on_output;
    bool setup = true;                           // false: skip the download/setup (re-decompile a set-up workspace)
    std::string side = "any";                    // "client" or "server": only that one's jar is fetched and decompiled; "any": each there is
};

// Decompile a Minecraft `version` (e.g. "a1.2.6", "c0.30_01c") into `workspace`. Returns the absolute path of the
// decompiled Java source directory, the `java_dir` input of java::transpile::convert; afterwards the mangled array
// parameters are repaired. Throws DecompileError on any failure.
std::filesystem::path decompile(std::string_view version, const std::filesystem::path& workspace,
                                const DecompileOptions& options);

// The original tooling names an array parameter from its JVM descriptor in some versions (Indev 20100213: `Block[] block;4`,
// `byte[] [B4`), which is not Java, while Fernflower's body still calls it `var4` (`var4/* $VF was: block;4 */`).
// The parameter takes the name the body uses. Renames them in every .java under `src` (bytes are kept as they
// are; only a file that had one is rewritten) and returns how many parameters were renamed.
std::size_t repair_array_params(const std::filesystem::path& src);

// The same repair over one source text; `renamed` receives the count.
std::string repair_array_params_text(std::string_view source, std::size_t& renamed);

}  // namespace cb::java::projects::minecraft::jar
