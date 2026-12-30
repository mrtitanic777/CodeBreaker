// toolchain/scratch.hpp -- the folder a build and a judge keep their work in.
#pragma once

#include <filesystem>
#include <span>
#include <string_view>

namespace cb::toolchain {

// Build scratch lives in the temp dir, not beside the source (it grew to many thousands of files under
// src/targets/win95 and slowed every search of the repo): <temp>/codebreaker/bodyverify/<parts...>.
std::filesystem::path scratch_dir(std::span<const std::string_view> parts = {});

}  // namespace cb::toolchain
