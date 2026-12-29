#include "toolchain/microsoft_switches.hpp"

#include <algorithm>
#include <string>
#include <vector>

#include "core/testing.hpp"

using cb::toolchain::compiler_arguments;
using cb::toolchain::compiler_arguments_32;

CB_TEST("toolchain.microsoft_switches.as_our_compiler_takes_them", [] {
    using V = std::vector<std::string>;
    const V base = {"-bt=dos", "-zq", "-w0", "-zl", "-ecc", "-zmsc", "-j", "-ei", "-zastd=c99", "-u__WATCOMC__", "-d_MSC_VER=800", "-fld"};
    auto with = [&](V extra) {
        V v = base;
        v.insert(v.end(), extra.begin(), extra.end());
        return v;
    };
    CB_CHECK((compiler_arguments("") == with({"-od"})));
    CB_CHECK((compiler_arguments("/AM /Gsw /Os") == with({"-mm", "-s", "-zW", "-os"})));
    CB_CHECK((compiler_arguments("-AL /G2 /Ox") == with({"-ml", "-2", "-obmilr", "-s"})));
    CB_CHECK((compiler_arguments("/Oxs") == with({"-obmilr", "-os", "-s"})));
    CB_CHECK((compiler_arguments("/Gs /Ox") == with({"-s", "-obmilr"})));
    CB_CHECK((compiler_arguments("/AMw /G3") == with({"-mm", "-zu", "-3", "-od"})));   // (SS is not DS)
    CB_CHECK((compiler_arguments("/Od") == with({"-od"})));
    CB_CHECK((compiler_arguments("/Ot") == with({"-ot"})));
    // (how functions begin for Windows is one word with -zmsc)
    auto entries = [&](const std::string& letters, V extra) {
        V v = with(extra);
        std::ranges::replace(v, std::string("-zmsc"), "-zmsc" + letters);
        return v;
    };
    CB_CHECK((compiler_arguments("/AM /GA") == entries("g", {"-mm", "-d_WINDOWS", "-od"})));
    CB_CHECK((compiler_arguments("/GD /GEfm") == entries("dfm", {"-d_WINDOWS", "-d_WINDLL", "-od"})));
    CB_CHECK((compiler_arguments("/GA /GEs") == entries("s", {"-d_WINDOWS", "-od"})));
    CB_CHECK((compiler_arguments("/AMu") == entries("u", {"-mm", "-zu", "-od"})));
    CB_CHECK((compiler_arguments("/Alnw /G1") == with({"-mm", "-zu", "-1", "-od"})));
    CB_CHECK((compiler_arguments("/FPi87") == with({"-fpi87", "-od"})));
    CB_CHECK((compiler_arguments("/AX /Zi /c") == with({"-mm", "-od"})));   // an unknown model is medium; other switches are not mapped
});

CB_TEST("toolchain.microsoft_switches.32_bit", [] {
    using V = std::vector<std::string>;
    const V base = {"-bt=nt", "-zq", "-w0", "-zl", "-eoc", "-3s", "-j", "-ei", "-zastd=c99", "-u__WATCOMC__", "-d_MSC_VER=900"};
    auto with = [&](V extra) {
        V v = base;
        v.insert(v.end(), extra.begin(), extra.end());
        return v;
    };
    CB_CHECK((compiler_arguments_32("") == with({"-ecc", "-zmsc"})));
    CB_CHECK((compiler_arguments_32("/O2 /Gz") == with({"-s", "-oilr", "-ecd", "-zmsc"})));
    CB_CHECK((compiler_arguments_32("/O1 /Gr") == with({"-s", "-oilr", "-ecf", "-zmss"})));   // (for size)
    CB_CHECK((compiler_arguments_32("/Z7 /Oy- /Op /Zp2") == with({"-d1+", "-of+", "-op", "-zp2", "-ecc", "-zmsc"})));
    const V fourth = compiler_arguments_32("/G4 /J");
    CB_CHECK(fourth[5] == "-4s" && fourth[6] == "-ei");   // (/J: a char has no sign)
});
