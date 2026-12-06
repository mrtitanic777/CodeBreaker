#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <format>
#include <map>
#include <string>

#include <nlohmann/json.hpp>

#include "core/fs.hpp"
#include "core/testing.hpp"
#include "recompile/sdk_import.hpp"
#include "xbox360/runtime/tables/constants.h"
#include "xbox360/runtime/tables/layouts.h"

using namespace cb;
namespace si = cb::recompile::sdk_import;

// The runtime's clean-room tables (src/xbox360/runtime/tables) and the console's ordinal names (the knowledge base)
// against what `codebreaker xbox sdk-import` reads from an installed SDK. Runs only where one is installed (XEDK names
// it, as the SDK's installer sets it); the SDK is read in place and nothing of it is kept.

namespace {
namespace sdktables {

const si::SdkFacts& sdk() {
    static const si::SdkFacts facts = si::read_sdk(testing::opt_in("XEDK", "an installed Xbox 360 SDK"));
    return facts;
}

}  // namespace sdktables
}  // namespace

CB_TEST("recompile.sdk_tables.constants: every constant the runtime names has the SDK's value", [] {
    const si::SdkFacts& sdk = sdktables::sdk();
    std::string wrong;
    for (const tables::Constant& c : tables::kConstants) {
        const auto it = sdk.headers.constants.find(c.name);
        if (it == sdk.headers.constants.end())
            wrong += std::format("  {}: not in the SDK's headers\n", c.name);
        else if (std::uint32_t(it->second) != c.value)
            wrong += std::format("  {}: 0x{:08X} here, 0x{:08X} in the SDK\n", c.name, c.value, std::uint32_t(it->second));
    }
    CB_CHECK_EQ(wrong, std::string());
});

CB_TEST("recompile.sdk_tables.layouts: every structure size and offset the runtime uses matches the SDK's layout", [] {
    const si::SdkFacts& sdk = sdktables::sdk();
    std::string wrong;
    for (const tables::LayoutFact& f : tables::kLayouts) {
        const auto it = sdk.headers.structs.find(f.type);
        if (it == sdk.headers.structs.end()) {
            wrong += std::format("  {}: not in the SDK's headers\n", f.type);
            continue;
        }
        std::uint32_t value = 0xFFFFFFFF;
        if (f.field == nullptr)
            value = it->second.size;
        else
            for (const si::Field& field : it->second.fields)
                if (field.name == f.field) value = field.offset;
        if (value != f.value)
            wrong += std::format("  {}.{}: 0x{:X} here, 0x{:X} in the SDK\n", f.type, f.field ? f.field : "(size)", f.value, value);
    }
    CB_CHECK_EQ(wrong, std::string());
});

CB_TEST("recompile.sdk_tables.ordinals: the knowledge base's ordinal names agree with the SDK's import libraries", [] {
    const si::SdkFacts& sdk = sdktables::sdk();
    const nlohmann::json known = nlohmann::json::parse(fs::read_text(testing::data_path("../config/knowledge/xbox360/ordinals.json")));
    std::map<std::string, std::map<std::uint32_t, std::string>> names;
    for (const auto& e : known.at("entries"))
        if (e.value("kind", "") == "export") names[e.at("module").get<std::string>()][e.at("ordinal").get<std::uint32_t>()] = e.at("name");
    std::size_t same = 0;
    std::string wrong;
    for (const auto& [module, table] : sdk.exports)
        for (const auto& [ordinal, name] : table) {
            const auto m = names.find(module);
            if (m == names.end()) continue;
            const auto n = m->second.find(ordinal);
            if (n == m->second.end()) continue;   // a name the community list lacks: not a disagreement
            if (n->second == name) same++;
            else wrong += std::format("  {}#{}: {} here, {} in the SDK\n", module, ordinal, n->second, name);
        }
    // The knowledge base names the exports of later system updates, and the import libraries call some by their C names
    // (sprintf for RtlSprintf, TlsAlloc for KeTlsAlloc): a few renames and aliases, not wrong numbers.
    const std::size_t differ = std::size_t(std::count(wrong.begin(), wrong.end(), '\n'));
    if (differ) std::fprintf(stderr, "%zu of %zu ordinal names differ (renamed or aliased since this SDK):\n%s", differ, same + differ, wrong.c_str());
    CB_CHECK(same > 1000);
    CB_CHECK(differ * 20 < same);   // under 5%
});
