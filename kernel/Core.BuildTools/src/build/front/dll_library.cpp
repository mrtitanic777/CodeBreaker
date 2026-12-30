#include "build/front/dll_library.hpp"

#include <algorithm>
#include <cstddef>
#include <format>
#include <string_view>
#include <utility>

#include "build/front/command_line.hpp"
#include "build/front/link_line.hpp"

namespace cb::build::front {
namespace {

bool is_decorated(std::string_view name) { return name.starts_with('?') || name.starts_with('@'); }

// _f, _f@8, @f@8 and ?f@... are what C and C++ make of f.
bool is_made_of(std::string_view symbol, std::string_view name) {
    if (symbol.size() <= name.size() || symbol.substr(1, name.size()) != name) return false;
    const std::string_view rest = symbol.substr(1 + name.size());
    const bool is_size = rest.size() > 1 && rest[0] == '@' && rest.find_first_not_of("0123456789", 1) == std::string_view::npos;
    switch (symbol[0]) {
    case '_': return rest.empty() || is_size;
    case '@': return is_size;
    case '?': return rest.starts_with('@');
    default: return false;
    }
}

class Completion {
public:
    Completion(DllDefinitions& definitions, const DllLibraryRequest& request) : out_(definitions), request_(request) {}

    void run() {
        if (request_.objects.empty() && request_.libraries.empty()) {
            for (Export& e : out_.dll.all) {
                const auto symbol = [](const std::string& name) { return is_decorated(name) ? name : "_" + name; };
                e.outside = symbol(e.name);
                if (!e.is_passed_on) e.inside = symbol(e.inside.empty() ? e.name : e.inside);
            }
        } else {
            for (const std::string& option : request_.exports) {
                add_export(out_, option, "LIB");
                if (out_.is_wrong) return;
            }
            for (Export& e : out_.dll.all) find(e);
            for (const ObjectNames& o : request_.objects) add_own_exports(o);
            for (const std::string& name : request_.wanted)
                if (!is_defined(name)) missing_.push_back(name);
        }
        if (!is_clear_) return fail("LIB : error LNK1152: cannot resolve one or more undecorated symbols");
        for (const std::string& name : missing_) out_.said.push_back("LIB : error LNK2001: unresolved external symbol \"" + name + "\"");
        if (!missing_.empty()) return fail(std::format("{} : error LNK1120: {} unresolved externals", request_.library, missing_.size()));
        number_exports(out_.dll.all);
    }

private:
    struct Found {
        std::string symbol, file;
    };
    void fail(const std::string& line) {
        out_.said.push_back(line);
        out_.is_wrong = true;
    }
    bool is_defined(const std::string& symbol) const {
        const auto has = [&](const ObjectNames& o) { return std::ranges::find(o.defined, symbol) != o.defined.end(); };
        return std::ranges::any_of(request_.objects, has) || std::ranges::any_of(request_.libraries, has);
    }
    static std::vector<Found> made_of(const std::vector<ObjectNames>& all, const std::string& name) {
        std::vector<Found> out;
        for (const ObjectNames& o : all)
            for (const std::string& symbol : o.defined)
                if (is_made_of(symbol, name) && std::ranges::none_of(out, [&](const Found& f) { return f.symbol == symbol; })) out.push_back({symbol, o.file});
        return out;
    }

    void find(Export& e) {
        if (e.is_passed_on) {
            e.outside = is_decorated(e.name) ? e.name : "_" + e.name;
            return;
        }
        const std::string wanted = e.inside.empty() ? e.name : e.inside;
        if (wanted.find('@') != std::string::npos) {        // (the whole symbol: it is taken as it is, and so is a new name)
            e.outside = e.name;
            e.inside = wanted;
            return;
        }
        std::vector<Found> found = made_of(request_.objects, wanted);
        if (found.empty()) found = made_of(request_.libraries, wanted);
        if (found.empty()) {
            missing_.push_back(e.name);
            return;
        }
        if (found.size() > 1) {
            const std::string& file = request_.definitions.empty() ? "LIB" : request_.definitions;
            out_.said.push_back(file + " : warning LNK4022: cannot find unique match for symbol \"" + wanted + "\"");
            for (const Found& f : found) out_.said.push_back(file + " : warning LNK4002: " + f.symbol + " defined in " + f.file);
            is_clear_ = false;
            return;
        }
        e.inside = found[0].symbol;
        e.outside = e.inside.substr(0, 1) + e.name + e.inside.substr(1 + wanted.size());
    }

    // -export:_f -export:_v,data, as __declspec(dllexport) puts them in. The DLL has f, but _f@4 as it is.
    void add_own_exports(const ObjectNames& object) {
        constexpr std::string_view kOption = "export:";
        for (const std::string& word : words_of(object.for_linker)) {
            if (word.empty() || (word[0] != '-' && word[0] != '/') || lower_case(std::string_view(word).substr(1, kOption.size())) != kOption) continue;
            DllDefinitions one;
            add_export(one, word.substr(1 + kOption.size()), object.file);
            if (one.dll.all.empty()) continue;
            Export e = std::move(one.dll.all[0]);
            if (e.inside.empty()) e.inside = e.name;
            e.outside = e.name;
            if (e.name.starts_with('_') && e.name.find('@') == std::string::npos) e.name.erase(0, 1);
            if (std::ranges::none_of(out_.dll.all, [&](const Export& o) { return o.name == e.name || o.outside == e.outside; })) out_.dll.all.push_back(std::move(e));
        }
    }

    DllDefinitions& out_;
    const DllLibraryRequest& request_;
    std::vector<std::string> missing_;
    bool is_clear_ = true;
};

}  // namespace

void complete(DllDefinitions& definitions, const DllLibraryRequest& request) {
    if (definitions.dll.dll.empty()) {
        const std::string name = request.name.empty() ? base_name(request.library) : request.name;
        definitions.dll.dll = extension(name).empty() ? name + ".dll" : name;
    }
    Completion(definitions, request).run();
}

}  // namespace cb::build::front
