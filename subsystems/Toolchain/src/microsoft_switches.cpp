#include "toolchain/microsoft_switches.hpp"

#include <algorithm>

#include "core/text.hpp"

namespace cb::toolchain {

namespace {
// Whether a memory model (/AMw, /Alfu) ends in one of these letters.
bool model_ends_in(std::string_view microsoft_switches, std::string_view letters) {
    return std::ranges::any_of(text::split_ws(microsoft_switches), [&](std::string_view word) {
        return word.size() >= 3 && word.size() <= 5 && (word[0] == '/' || word[0] == '-') && word[1] == 'A' && letters.find(word.back()) != std::string_view::npos;
    });
}
}  // namespace

bool has_own_stack_segment(std::string_view microsoft_switches) { return model_ends_in(microsoft_switches, "wu"); }
bool loads_data_segment(std::string_view microsoft_switches) { return model_ends_in(microsoft_switches, "u"); }

std::vector<std::string> compiler_arguments(std::string_view microsoft_switches) {
    // (dos: no Windows prolog -- /Gw gives -zW; no __WATCOMC__: headers ask it for what Microsoft C has a word for, such as _fastcall)
    std::vector<std::string> out = {"-bt=dos", "-zq", "-w0", "-zl", "-ecc", "-zmsc", "-j", "-ei", "-zastd=c99", "-u__WATCOMC__", "-d_MSC_VER=800", "-fld"};
    std::string entries;   // how functions begin for Windows: letters behind -zmsc
    const auto put_away = [&](std::string_view one) { std::erase(out, std::string(one)); };
    bool says_how_to_optimize = false;
    for (const std::string_view word : text::split_ws(microsoft_switches)) {
        const std::string_view f = text::ltrim(word.substr(std::min(word.size(), word.find_first_not_of("/-"))));
        says_how_to_optimize = says_how_to_optimize || f.starts_with('O');
        if (f.starts_with('A')) {
            // (/Alfw: the sizes of code and of data, and what is known of SS, each with a small letter; /AMw has the last of them beside a model)
            const auto has = [&](char c) { return f.find(c) != std::string_view::npos; };
            const bool sizes = f.size() >= 3 && (f[1] == 's' || f[1] == 'l');
            const std::string_view model = f.substr(0, 2);
            if (sizes) out.push_back(has('h') ? "-mh" : f[1] == 's' ? (has('f') ? "-mc" : "-ms") : (has('f') ? "-ml" : "-mm"));
            else if (f.size() < 2 || f[1] < 'a') out.push_back(model == "AS" ? "-ms" : model == "AM" ? "-mm" : model == "AC" ? "-mc" : model == "AL" ? "-ml" : model == "AH" ? "-mh" : model == "AT" ? "-ms" : "-mm");
            if (has('w') || has('u')) out.push_back("-zu");
            if (has('u')) entries += 'u';
        } else if (f.starts_with("GA") || f.starts_with("GD")) {
            entries += f[1] == 'A' ? 'g' : 'd';
            out.push_back("-d_WINDOWS");
            if (f[1] == 'D') out.push_back("-d_WINDLL");
        } else if (f.starts_with("GE")) {
            for (const char c : f.substr(2)) {
                if (c == 'a' || c == 's' || c == 'd') std::erase_if(entries, [](char e) { return e == 'a' || e == 's' || e == 'd' || e == 'g'; });
                if (c != 'e') entries += c;
            }
        } else if (f.starts_with("Gt")) out.push_back("-zt" + (f.size() > 2 ? "=" + std::string(f.substr(2)) : std::string()));
        else if (f == "Gc" || f == "Gr") {
            put_away("-ecc");
            out.push_back(f == "Gc" ? "-ecp" : "-ecf");
        } else if (f == "J") put_away("-j");
        else if (f.starts_with("Zp")) out.push_back("-zp=" + (f.size() > 2 ? std::string(f.substr(2)) : std::string("1")));
        else if (f.starts_with('G')) {
            for (const char c : f.substr(1)) {
                if (c == '1') out.push_back("-1");
                else if (c == '2') out.push_back("-2");
                else if (c == '3') out.push_back("-3");
                else if (c == 's') out.push_back("-s");
                else if (c == 'e') std::erase(out, "-s");
                else if (c == 'w') out.push_back("-zW");
                else if (c == 'W') entries += 'r';
                else if (c == 'q') entries += 'm';
            }
        } else if (f == "FPi87" || f == "FPc87") out.push_back("-fpi87");
        else if (f == "FPa" || f == "FPc") out.push_back("-fpc");
        else if (f.starts_with("Ob")) continue;   // (what is done with inline functions, which Open Watcom's C has not)
        else if (f.starts_with('O')) {
            const std::string_view opts = f.substr(1);
            const bool has_x = opts.find('x') != std::string_view::npos;
            out.push_back(opts == "d" ? "-od" : has_x ? "-obmilr" : "-o" + std::string(opts));
            if (has_x && opts.find('s') != std::string_view::npos) out.push_back("-os");
            if (has_x && opts.find('h') != std::string_view::npos) out.push_back("-oh");   // (no switch of Microsoft's: code shorter than its compiler makes)
            if (has_x && std::find(out.begin(), out.end(), "-s") == out.end()) out.push_back("-s");   // (/Ox: no stack checks, as with /Gs)
        }
    }
    if (!says_how_to_optimize) out.emplace_back("-od");   // (without any /O Visual C++ 1.52c does not optimize)
    if (!entries.empty()) {
        std::ranges::sort(entries);
        entries.erase(std::unique(entries.begin(), entries.end()), entries.end());
        std::ranges::replace(out, std::string("-zmsc"), "-zmsc" + entries);
    }
    return out;
}

std::vector<std::string> compiler_arguments_32(std::string_view microsoft_switches) {
    std::string processor = "-3s";
    std::string_view shape = "-zmsc", convention = "-ecc", characters = "-j";
    std::vector<std::string> given;
    for (const std::string_view word : text::split_ws(microsoft_switches)) {
        const std::string_view f = text::ltrim(word.substr(std::min(word.size(), word.find_first_not_of("/-"))));
        if (f == "Gz") convention = "-ecd";
        else if (f == "Gr") convention = "-ecf";
        else if (f == "Gs" || f == "O1" || f == "O2" || f.starts_with("Ox")) given.emplace_back("-s");
        if (f.size() == 2 && f[0] == 'G' && f[1] >= '3' && f[1] <= '6') processor = std::string("-") + f[1] + "s";
        if (f == "O1" || f == "Os") shape = "-zmss";
        if (f == "Od") given.emplace_back("-od");
        // (not -os for /O1: it reaches the arguments through EBP, which Visual C++ does not)
        else if (f == "O1" || f == "O2" || f.starts_with("Ox") || f.starts_with("Og")) given.emplace_back("-oilr");
        else if (f == "Oh") given.emplace_back("-oh");        // (no switch of Microsoft's: code shorter than its compiler makes)
        else if (f == "Oy-") given.emplace_back("-of+");      // a frame by EBP in every function
        else if (f == "Op") given.emplace_back("-op");        // a float has no more digits than its type
        else if (f == "Zi" || f == "Z7") given.emplace_back("-d1+");
        else if (f == "Zd") given.emplace_back("-d1");
        else if (f == "J") characters = "";
        else if (f.starts_with("Zp")) given.push_back("-zp" + std::string(f.size() == 2 ? "1" : f.substr(2)));
    }
    std::vector<std::string> out = {"-bt=nt", "-zq", "-w0", "-zl", "-eoc", processor};
    if (!characters.empty()) out.emplace_back(characters);
    out.insert(out.end(), {"-ei", "-zastd=c99", "-u__WATCOMC__", "-d_MSC_VER=900"});
    out.insert(out.end(), given.begin(), given.end());
    out.emplace_back(convention);
    out.emplace_back(shape);
    return out;
}

}  // namespace cb::toolchain
