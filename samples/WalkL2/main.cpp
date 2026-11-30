// WalkL2 -- a function as L2, CodeBreaker's one intermediate form, walked as a tree, from C++ (cb.hpp). The decompiler writes L2 and every
// back end reads it, so the walk that reads a decompiled x86 function reads a C# or Java program's document the same way.
//
//     WalkL2 lz32.dll LZCopy              the decompiler's L2 document of a function: its tree, and how many nodes of each kind
//     WalkL2 lz32.dll                     the first function the file names
//     WalkL2 --read bank.l2.json          any L2 document, read from its JSON (cb_l2_read)
//
// After the walk the document is written as JSON (cb_l2_write) and read back (cb_l2_read), and the two trees compared node by node.
#include <cstdio>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <string_view>

#include "cb/cb.hpp"
#include "framework.h"

namespace {

constexpr int kDepth = 5;   // (deeper nodes are counted, not printed)

const char* category_name(cb_l2_category c) {
    switch (c) {
        case CB_L2_DECLARATION: return "decl";
        case CB_L2_STATEMENT: return "stmt";
        case CB_L2_EXPRESSION: return "expr";
    }
    return "?";
}

struct Walked {
    std::size_t nodes = 0;
    std::map<std::string, std::size_t, std::less<>> kinds;
};

void walk(const cb::sdk::L2Node& node, int depth, Walked& walked) {
    ++walked.nodes;
    ++walked.kinds[std::string(node.kind())];
    if (depth <= kDepth) {
        std::cout << std::string(static_cast<std::size_t>(depth) * 2, ' ') << node.kind() << " (" << category_name(node.category()) << ")";
        if (!node.name().empty()) std::cout << " " << node.name();
        if (!node.type().empty()) std::cout << " : " << node.type();
        if (node.line() != 0) std::cout << "  line " << node.line();
        std::cout << "\n";
    }
    for (const cb::sdk::L2Node child : node.children()) walk(child, depth + 1, walked);
}

// Whether two trees say the same, node by node: kind, name, type and children.
bool same_tree(const cb::sdk::L2Node& a, const cb::sdk::L2Node& b) {
    if (a.kind() != b.kind() || a.name() != b.name() || a.type() != b.type() || a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i)
        if (!same_tree(a[i], b[i])) return false;
    return true;
}

void show(const cb::sdk::L2Doc& doc) {
    Walked walked;
    walk(doc.root(), 0, walked);
    std::cout << "\n" << walked.nodes << " nodes:";
    for (const auto& [kind, count] : walked.kinds) std::cout << " " << kind << " " << count;
    std::cout << "\n";
    const double t = fw_seconds();
    const cb::sdk::String json = doc.write();
    const cb::sdk::L2Doc again = cb::sdk::L2Doc::read(json.view());
    fw_timed("cb_l2_write + cb_l2_read", t);
    std::cout << "written as " << json.size() << " bytes of L2 JSON and read back: " << (same_tree(doc.root(), again.root()) ? "the same tree" : "A DIFFERENT TREE")
              << "\n";
}

}  // namespace

int main(int argc, char** argv) {
    static const char* const switches[] = {"--read", nullptr};
    fw_args args;
    fw_parse(argc, argv, "WalkL2 <file> [function] | --read <document.l2.json>", 1, switches, &args);
    fw_start(&args);
    try {
        if (args.flags[0]) {
            std::ifstream in(args.values[0], std::ios::binary);
            if (!in) {
                std::cerr << "WalkL2: " << args.values[0] << " cannot be read\n";
                return 1;
            }
            std::ostringstream text;
            text << in.rdbuf();
            const double t = fw_seconds();
            const cb::sdk::L2Doc doc = cb::sdk::L2Doc::read(text.str());
            fw_timed("cb_l2_read", t);
            std::cout << fw_file_name(args.values[0]) << "\n";
            show(doc);
        } else {
            cb::sdk::Binary binary = cb::sdk::Binary::open(args.values[0]);
            const cb::sdk::Function f = args.count > 1 ? binary.function(args.values[1]) : binary.functions()[0];
            const double t = fw_seconds();
            const cb::sdk::L2Doc doc = cb::sdk::L2Doc::open(f);
            fw_timed("cb_l2_open_function", t);
            std::cout << fw_file_name(args.values[0]) << " " << f.name() << " at " << cb::sdk::address_text(f.address()) << "\n";
            show(doc);
        }
    } catch (const cb::sdk::Error& e) {
        std::cerr << args.program << ": " << cb_status_name(e.status()) << ": " << e.what() << "\n";
        fw_stop();
        return 1;
    }
    fw_stop();
    return 0;
}
