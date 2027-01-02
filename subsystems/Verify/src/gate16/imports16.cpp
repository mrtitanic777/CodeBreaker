#include "verify/gate16/imports16.hpp"

#include <algorithm>
#include <cstddef>
#include <format>
#include <variant>
#include <vector>

#include "core/bytes.hpp"
#include "core/text.hpp"

namespace cb::verify::gate16 {

ImportSites::ImportSites(const formats::ne::Module& module) {
    const std::vector<std::string> modules = module.module_refs();
    const ByteView data = module.data();
    std::uint32_t segment = 0;
    for (const formats::ne::Segment& s : module.segments()) {
        ++segment;
        if (s.file_offset == 0) continue;
        const std::size_t from = std::min<std::size_t>(s.file_offset, data.size());
        const ByteView bytes = data.subspan(from, std::min<std::size_t>(s.length, data.size() - from));
        for (const formats::ne::Relocation& r : module.relocations(s)) {
            const auto* by_ordinal = std::get_if<formats::ne::ImportOrdinalRef>(&r.target);
            const auto* by_name = std::get_if<formats::ne::ImportNameRef>(&r.target);
            if (by_ordinal == nullptr && by_name == nullptr) continue;
            const std::size_t of = by_ordinal != nullptr ? by_ordinal->module : by_name->module;
            const std::string import = text::upper(of >= 1 && of <= modules.size() ? modules[of - 1] : "?") + "." +
                                       (by_ordinal != nullptr ? std::format("@{}", by_ordinal->ordinal) : text::upper(module.imported_name(by_name->name_offset)));
            // (a place holds the next one's that is fixed up alike, up to FFFFh)
            std::uint32_t at = r.offset;
            for (std::size_t hops = 0; hops < bytes.size() && at + 1 < bytes.size(); ++hops) {
                if (!sites_[segment].emplace(at, import).second) break;
                const std::uint32_t next = static_cast<std::uint32_t>(bytes[at]) | static_cast<std::uint32_t>(bytes[at + 1]) << 8;
                if (r.additive() || next == 0xFFFF) break;
                at = next;
            }
        }
    }
}

std::set<std::string> ImportSites::of(std::uint32_t segment, const std::vector<decompile::describe::Insn>& body) const {
    std::set<std::string> out;
    const auto sites = sites_.find(segment);
    if (sites == sites_.end()) return out;
    for (const decompile::describe::Insn& i : body)
        for (auto at = sites->second.lower_bound(static_cast<std::uint32_t>(i.address)); at != sites->second.end() && at->first < i.end(); ++at) out.insert(at->second);
    return out;
}

std::set<std::string> ImportSites::within(std::uint32_t segment, std::uint32_t from, std::uint32_t end) const {
    std::set<std::string> out;
    const auto sites = sites_.find(segment);
    if (sites == sites_.end()) return out;
    for (auto at = sites->second.lower_bound(from); at != sites->second.end() && at->first < end; ++at) out.insert(at->second);
    return out;
}

std::optional<std::string> foreign_import(const std::set<std::string>& ours, const std::set<std::string>& original, const std::set<std::int64_t>& numbers) {
    const std::string shift = "KERNEL.@113", step = "KERNEL.@114";
    const bool huge = original.contains(shift) || original.contains(step);   // (the one is the other's power of two)
    for (const std::string& import : ours) {
        if (original.contains(import)) continue;
        if (import == shift && (huge || numbers.contains(3))) continue;
        if (import == step && (huge || numbers.contains(8))) continue;
        return import;
    }
    return std::nullopt;
}

}  // namespace cb::verify::gate16
