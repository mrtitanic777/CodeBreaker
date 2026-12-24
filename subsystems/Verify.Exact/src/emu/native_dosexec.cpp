#include "exact/emu/native_dosexec.hpp"

#include "core/dynlib.hpp"
#include "core/error.hpp"
#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/sys.hpp"
#include "core/text.hpp"

namespace cb::exact::emu::native_dosexec {

bool switched_off() {
    return !env::flag("CB_NATIVE_DOSEXEC", true);
}

dos::Limits limits_from_environment(double fast_limit) {
    dos::Limits l;
    l.fast_limit = fast_limit;
    if (const auto v = env::get("DOSRUN_DPMI_LIMIT")) {
        try {
            std::size_t used = 0;
            const double seconds = std::stod(*v, &used);
            if (used == v->size() && seconds > 0) l.dpmi_limit = seconds;
        } catch (const std::exception&) {   // not a number: the default stands
        }
    }
    if (const auto v = env::get("DOSRUN_DRIVE"))
        if (const auto drive = text::parse_int<int>(text::trim(*v), 10)) l.drive = *drive;
    l.debug = env::flag("DOSRUN_DEBUG");
    return l;
}

Places locate(const config::Config& config) {
    Places p;
    const std::filesystem::path root = config.checkout_root();
    if (const auto env = env::get("CB_UNICORN_DLL"); env && !env->empty()) {
        p.unicorn = fs::from_text(*env);
        return p;
    }
    if constexpr (sys::kWindows) {
        p.unicorn = root / "thirdparty" / "Bundled" / "bin" / "unicorn.dll";
    } else {
        // (third_party/bin holds the Windows DLLs: the library built for this system is the one the build put beside the programs)
        const std::string name = DynLib::file_name_for("unicorn");
        for (const std::filesystem::path& dir : DynLib::search_dirs()) {
            std::error_code ec;
            if (std::filesystem::is_regular_file(dir / name, ec)) {
                p.unicorn = dir / name;
                return p;
            }
        }
        p.unicorn = root / "thirdparty" / "Bundled" / "bin" / name;
    }
    return p;
}

Opened open(const Places& places, const dos::Limits& limits) {
    Opened out;
    if (switched_off()) {
        out.why.push_back("the DOS executive is switched off (CB_NATIVE_DOSEXEC)");
        return out;
    }
    try {
        out.executive = dos::Executive::load(places.unicorn, limits);
    } catch (const Error& e) {   // a Unicorn that is missing or will not start, or no executive here: the lanes fall back by this reason
        out.why.push_back(e.what());
    }
    return out;
}

}  // namespace cb::exact::emu::native_dosexec
