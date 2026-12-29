#include "toolchain/microsoft_switches.hpp"

#include <algorithm>

#include "core/text.hpp"

namespace cb::toolchain {

bool has_own_stack_segment(std::string_view microsoft_switches) {
    for (const std::string_view word : text::split_ws(microsoft_switches))
        if (word.size() == 4 && (word[0] == '/' || word[0] == '-') && word[1] == 'A' && (word[3] == 'w' || word[3] == 'u')) return true;
    return false;
}

std::vector<std::string> compiler_arguments(std::string_view microsoft_switches) {
    // (dos: no Windows prolog -- /Gw gives -zW; no __WATCOMC__: headers ask it for what Microsoft C has a word for, such as _fastcall)
    std::vector<std::string> out = {"-bt=dos", "-zq", "-w0", "-zl", "-ecc", "-zmsc", "-j", "-ei", "-zastd=c99", "-u__WATCOMC__", "-d_MSC_VER=800"};
    bool says_how_to_optimize = false;
    for (const std::string_view word : text::split_ws(microsoft_switches)) {
        const std::string_view f = text::ltrim(word.substr(std::min(word.size(), word.find_first_not_of("/-"))));
        says_how_to_optimize = says_how_to_optimize || f.starts_with('O');
        if (f.starts_with('A')) {
            const std::string_view model = f.substr(0, 2);
            out.push_back(model == "AS" ? "-ms" : model == "AM" ? "-mm" : model == "AC" ? "-mc" : model == "AL" ? "-ml" : "-mm");
            if (has_own_stack_segment(word)) out.push_back("-zu");
        } else if (f.starts_with('G')) {
            for (const char c : f.substr(1)) {
                if (c == '2') out.push_back("-2");
                else if (c == '3') out.push_back("-3");
                else if (c == 's') out.push_back("-s");
                else if (c == 'e') std::erase(out, "-s");
                else if (c == 'w') out.push_back("-zW");
            }
        } else if (f.starts_with('O')) {
            const std::string_view opts = f.substr(1);
            const bool has_x = opts.find('x') != std::string_view::npos;
            out.push_back(opts == "d" ? "-od" : has_x ? "-obmilr" : "-o" + std::string(opts));
            if (has_x && opts.find('s') != std::string_view::npos) out.push_back("-os");
            if (has_x && opts.find('h') != std::string_view::npos) out.push_back("-oh");   // (no switch of Microsoft's: code shorter than its compiler makes)
            if (has_x && std::find(out.begin(), out.end(), "-s") == out.end()) out.push_back("-s");   // (/Ox: no stack checks, as with /Gs)
        }
    }
    if (!says_how_to_optimize) out.emplace_back("-od");   // (without any /O Visual C++ 1.52c does not optimize)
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
