// formats/standard_probes.cpp -- the corpus's probes over the real readers (base/corpus.hpp, standard_probes; defined here, as the readers are).
#include "base/corpus.hpp"

#include "core/text.hpp"
#include "formats/detect.hpp"
#include "formats/ne.hpp"

namespace cb::base {

FormatProbes standard_probes() {
    FormatProbes probes;
    probes.lane = [](const std::filesystem::path& p) -> std::optional<Lane> {
        const std::optional<formats::detect::Lane> l = formats::detect::lane(p);
        if (!l) return std::nullopt;
        switch (*l) {
        case formats::detect::Lane::Pe: return Lane::Pe;
        case formats::detect::Lane::Ne: return Lane::Ne;
        case formats::detect::Lane::Le: return Lane::Le;
        case formats::detect::Lane::Dos: return Lane::Dos;
        }
        return std::nullopt;
    };
    probes.boot_image_modules = [](const std::filesystem::path& image, const std::filesystem::path& overlay) {
        std::vector<BootModule> out;
        for (const auto& [name, module] : formats::ne::open_boot_image_files(image, overlay))
            out.push_back(BootModule{text::lower(formats::ne::boot_module_file_name(module)), module.standalone()});
        return out;
    };
    return probes;
}

}  // namespace cb::base
