// app/layers_test.cpp -- the layering check of docs/sdk/README.md, "The rules" (rule 3: layers point one way), run with every gate.
//
// Every #include in product code under src/ whose target lives in a higher layer than the includer is an upward include. The ones
// still in the tree are listed in tools/sdk/layer_baseline.txt. The test fails on an upward include not in the list (a new one: move
// the shared piece down, or invert the dependency with an interface the lower area owns) and on a listed one that no longer occurs
// (fixed: take it off, so the list only shrinks). CB_LAYERS_UPDATE=1 rewrites the list from the tree; use it only after removing
// upward includes.
//
// The second check is rule 2 (areas have a public face): a header an area marks private -- one under a detail/ or internal/
// folder, or named *_internal, *_impl, *_private or *_detail -- is included only from its own area. There is no list for it: the
// tree has none, and a new one is a header to make public (or the code that needs it to move into the area).
//
// It sits in app, the top layer, because it reads the whole tree and depends on nothing but core.

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"

namespace {

namespace stdfs = std::filesystem;

// Lowest first: rule 3 of docs/sdk/README.md. An area not listed is not checked.
const std::vector<std::vector<std::string_view>>& layers() {
    static const std::vector<std::vector<std::string_view>> l = {
        {"core", "base"},
        {"formats", "platforms", "l2", "toolchain", "symbols", "store", "knowledge", "jobs"},
        {"decompile", "emulate", "analyze", "invert", "exact", "coverage", "compare"},
        {"translate", "source", "build", "naming", "dotnet", "dotnet_client", "java", "xna", "recompile", "port", "verify", "conform"},
        {"engine", "files"},
        {"app", "ui", "sdk"},
    };
    return l;
}

int layer_of(std::string_view area) {
    for (std::size_t i = 0; i < layers().size(); ++i)
        if (std::find(layers()[i].begin(), layers()[i].end(), area) != layers()[i].end()) return static_cast<int>(i);
    return -1;
}

// The area a file belongs to: its first folder, except translate's typed tree and documents, which are the L2 hub everything emits into.
// The L2 hub lives in translate/ until it is its own folder: the typed tree and its documents, the library facade every caller writes
// C and C++17 through (native_l2), the two back ends on the tree, and their helpers (jmodel, the Java object model the C++17 tree shares with
// the C, Go and Rust Java writers; l2_kit, the literal and tree helpers every L2 back end shares, and the one Decline). Together they include nothing above core.
std::string area_of(std::string_view rel) {
    for (std::string_view l2 : {"translate/ir/", "translate/ir.hpp", "translate/ir.cpp", "translate/ir_index.", "translate/rewrite.", "translate/desugar.", "translate/l2.hpp", "translate/l2.cpp", "translate/native_l2.",
                                "translate/support/", "translate/backends/c/", "translate/backends/c.hpp", "translate/backends/c.cpp",
                                "translate/backends/cpp17_tree/", "translate/backends/jmodel.", "translate/backends/l2_kit.", "translate/decline.hpp"})
        if (rel.starts_with(l2)) return "l2";
    return std::string(rel.substr(0, rel.find('/')));
}

// Tests, their helpers (*_test_image.hpp: test inputs built in code, included only by tests) and programs of their own (*_main.cpp:
// harnesses and helper hosts, built apart from the area's library) sit above every layer.
bool is_test(std::string_view rel) {
    return rel.ends_with("_main.cpp") || rel.ends_with("_test_image.hpp") || rel.ends_with("_test.cpp") || rel.ends_with("_test.cc") || rel.ends_with("_test.hpp") || rel.find("/tests/") != std::string_view::npos;
}

bool is_source(const stdfs::path& p) {
    static const std::set<std::string> ext = {".cpp", ".cc", ".cxx", ".c", ".hpp", ".hh", ".h", ".inc"};
    return ext.contains(p.extension().string());
}

std::string normal(const stdfs::path& p) { return p.lexically_normal().generic_string(); }

struct Edge {
    std::string from, to, from_area, to_area;
};

bool is_private(std::string_view rel) {
    const std::string_view file = rel.substr(rel.rfind('/') + 1);
    const std::string_view stem = file.substr(0, file.find('.'));
    for (std::string_view tail : {"_internal", "_impl", "_private", "_detail"})
        if (stem.ends_with(tail)) return true;
    return rel.find("/detail/") != std::string_view::npos || rel.find("/internal/") != std::string_view::npos;
}

// Every #include in product code from a file of a checked area to another file of the tree.
std::vector<Edge> includes(const stdfs::path& /*src: Migration walks every component's src/*/) {
    std::set<std::string> files;
    std::map<std::string, stdfs::path> where;   // (Migration: the old src/ is one src/ per component; rel -> the file)
    for (const stdfs::path& root : cb::testing::migrated_source_roots())
    for (auto it = stdfs::recursive_directory_iterator(root); it != stdfs::recursive_directory_iterator(); ++it) {
        const std::string name = it->path().filename().string();
        if (it->is_directory() && (name == "third_party" || name == "testdata" || name == "tests")) {
            it.disable_recursion_pending();
            continue;
        }
        if (it->is_regular_file() && is_source(it->path())) {
            files.insert(cb::testing::migrated_area_relative(it->path()));
            where[cb::testing::migrated_area_relative(it->path())] = it->path();
        }
    }
    std::vector<Edge> found;
    for (const std::string& rel : files) {
        if (is_test(rel)) continue;
        const std::string from_area = area_of(rel);
        const int from_layer = layer_of(from_area);
        if (from_layer < 0) continue;
        std::ifstream in(where.at(rel));
        const stdfs::path here = stdfs::path(rel).parent_path();
        for (std::string line; std::getline(in, line);) {
            const std::size_t hash = line.find_first_not_of(" \t");
            if (hash == std::string::npos || line[hash] != '#') continue;
            const std::size_t word = line.find_first_not_of(" \t", hash + 1);
            if (word == std::string::npos || line.compare(word, 7, "include") != 0) continue;
            const std::size_t open = line.find('"', word + 7);
            const std::size_t close = open == std::string::npos ? open : line.find('"', open + 1);
            if (close == std::string::npos) continue;
            const std::string inc = line.substr(open + 1, close - open - 1);
            std::string to;
            for (const std::string& cand : {normal(here / inc), normal(stdfs::path(inc))})
                if (files.contains(cand)) {
                    to = cand;
                    break;
                }
            if (to.empty()) continue;
            found.push_back({rel, to, from_area, area_of(to)});
        }
    }
    return found;
}

std::set<std::string> upward_includes(const stdfs::path& src) {
    std::set<std::string> found;
    for (const Edge& e : includes(src))
        if (e.to_area != e.from_area && layer_of(e.to_area) > layer_of(e.from_area)) found.insert(e.from + " -> " + e.to);
    return found;
}

}  // namespace

CB_TEST("app.layers.includes_point_down_except_the_listed_ones", [] {
    const stdfs::path src = stdfs::path(CB_SOURCE_DIR);
    const stdfs::path baseline = src.parent_path() / "tools" / "Scripts" / "src" / "sdk" / "layer_baseline.txt";
    const std::set<std::string> now = upward_includes(src);
    if (cb::env::flag("CB_LAYERS_UPDATE")) {
        std::ofstream out(baseline, std::ios::binary);
        out << "# Upward includes still in the tree (app.layers test, docs/sdk/README.md rule 3). This list only shrinks.\n";
        for (const std::string& line : now) out << line << "\n";
        return;
    }
    std::set<std::string> known;
    std::ifstream in(baseline);
    for (std::string line; std::getline(in, line);) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        if (!line.empty() && line[0] != '#') known.insert(line);
    }
    std::vector<std::string> added, fixed;
    std::set_difference(now.begin(), now.end(), known.begin(), known.end(), std::back_inserter(added));
    std::set_difference(known.begin(), known.end(), now.begin(), now.end(), std::back_inserter(fixed));
    std::ostringstream why;
    for (const std::string& a : added) why << "\n  new upward include (move the shared piece down, or invert the dependency): " << a;
    for (const std::string& f : fixed) why << "\n  fixed (take it off tools/sdk/layer_baseline.txt, or run with CB_LAYERS_UPDATE=1): " << f;
    if (!added.empty() || !fixed.empty()) ::cb::testing::record_failure(__FILE__, __LINE__, "the layering moved:" + why.str());
});

CB_TEST("app.layers.private_headers_are_included_only_from_their_own_area", [] {
    std::ostringstream why;
    for (const Edge& e : includes(stdfs::path(CB_SOURCE_DIR)))
        if (e.to_area != e.from_area && is_private(e.to))
            why << "\n  " << e.from << " -> " << e.to << " (" << e.to_area << "'s private header: make what is needed public, or move the code into " << e.to_area << ")";
    if (!why.str().empty()) ::cb::testing::record_failure(__FILE__, __LINE__, "private headers included from other areas:" + why.str());
});
