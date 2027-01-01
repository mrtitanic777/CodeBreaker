// Tests of a Rust program's functions laid out as the source files they were made from (decompile/rust_files).
#include <algorithm>
#include <map>
#include <string>

#include <nlohmann/json.hpp>

#include "core/json.hpp"
#include "core/testing.hpp"
#include "decompile/rust_files.hpp"
#include "l2/l2.hpp"

using namespace cb;
namespace rf = cb::decompile::rust_files;

CB_TEST("decompile.rust_files.each_function_is_in_the_file_it_was_written_in", [] {
    const formats::pe::Image image = formats::pe::Image::open(testing::data_path("formats/testdata/language/rust_hello.exe"));
    const auto places = formats::rust_places::find(image);
    Arena arena;
    std::vector<std::string> order;
    std::map<std::string, std::uint64_t> addresses;
    std::map<std::string, const translate::ir::Node*> trees;
    OrderedMap<std::string, std::string> texts;
    for (const std::uint32_t rva : image.x64_function_starts()) {
        const std::string name = "f" + std::to_string(rva);
        order.push_back(name);
        addresses[name] = image.header().image_base + rva;
        texts.insert_or_assign(name, "void " + name + "(void)\n\n{\n  return;\n}");
        // (every other one has a tree: those without stay C, and say so)
        if (order.size() % 2 == 1)
            trees[name] = translate::l2::from_json(arena, Json{{"node", "MethodDecl"}, {"name", name}, {"kind", "function"}, {"params", Json::array()}, {"ret", Json{{"kind", "void"}}}, {"body", Json::array()}});
    }
    const auto write = [](Arena&, const translate::rust_crate::Trees& functions, const translate::rust_crate::Options&) {
        translate::rust_crate::Crate crate;
        for (const auto& [name, tree] : functions) crate.functions.push_back({name, tree != nullptr ? "fn " + name + "() {}\n" : "", tree != nullptr ? "" : "the decompiler gave no tree"});
        return crate;
    };
    const rf::Source made = rf::source({&image, &places, &order, &addresses, &trees, &texts, &arena, write, "hello"});
    CB_CHECK_EQ(made.written, trees.size());
    CB_CHECK_EQ(made.written + made.left.size(), order.size());
    CB_CHECK(made.placed > 0 && made.placed < order.size());
    CB_CHECK_EQ(made.files.front().first, std::string("hello.rs"));
    std::size_t functions = 0;
    for (const auto& [path, text] : made.files) {
        CB_CHECK(path.ends_with(".rs") && path.find("..") == std::string::npos && path.find('\\') == std::string::npos);
        if (path != "hello.rs") CB_CHECK(made.files.front().second.find("#[path = \"" + path + "\"]") != std::string::npos);
        for (std::size_t at = text.find("// at 0x"); at != std::string::npos; at = text.find("// at 0x", at + 1)) ++functions;
    }
    CB_CHECK_EQ(functions, order.size());   // (each once: none lost, none twice)
    CB_CHECK(made.text.find("is not written as Rust: the decompiler gave no tree. As C:\n// void f") != std::string::npos);
});
