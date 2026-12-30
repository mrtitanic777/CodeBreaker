#include "toolchain/scratch.hpp"

#include "core/testing.hpp"

using cb::toolchain::scratch_dir;

CB_TEST("toolchain.scratch.scratch_lives_in_temp", [] {
    const std::string_view parts[] = {"lz32", "run1"};
    const auto p = scratch_dir(parts);
    CB_CHECK(p.string().find("bodyverify") != std::string::npos);
    CB_CHECK_EQ(p.filename().string(), "run1");
    CB_CHECK_EQ(p.parent_path().filename().string(), "lz32");
    CB_CHECK(scratch_dir().filename().string().starts_with("bodyverify"));   // ("bodyverify-2" while another program has the first)
    CB_CHECK_EQ(scratch_dir().string(), scratch_dir().string());
});
