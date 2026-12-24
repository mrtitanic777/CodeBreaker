// decompile/cpp_files_test.cpp -- a recovered C++ program cut into a header and a source file a class.
#include "decompile/cpp_files.hpp"

#include <map>

#include "core/testing.hpp"

namespace {

using cb::decompile::cpp_files::by_class;
using cb::decompile::cpp_files::Layout;

// The text as the native writer lays it out: helpers, a class, the globals, prototypes, then the bodies (lines numbered from 1).
constexpr const char* kText =
    "#include <cstdint>\n"                        // 1
    "namespace Sexy { class Widget; }\n"          // 2
    "namespace Sexy {\n"                          // 3
    "class Widget {\n"                            // 4
    "public:\n"                                   // 5
    "    void Draw();\n"                          // 6
    "};\n"                                        // 7
    "}\n"                                         // 8
    "extern \"C\" std::uint32_t g10 = 5;\n"       // 9
    "static double g20 = 0.5;\n"                  // 10
    "extern \"C\" void sub_401000();\n"           // 11
    "// draws it\n"                               // 12
    "void Sexy::Widget::Draw() {\n"               // 13
    "}\n"                                         // 14
    "\n"                                          // 15
    "extern \"C\" void Widget__Layout() {\n"      // 16
    "}\n"                                         // 17
    "\n"                                          // 18
    "extern \"C\" void sub_401000() {\n"          // 19
    "}\n"                                         // 20
    "#pragma comment(linker, \"/x\")\n";          // 21

Layout layout() {
    Layout l;
    l.classes = {{"Sexy::Widget", 3, 8}};
    l.bodies = {{"Sexy::Widget::Draw", 13, 14}, {"Widget__Layout", 16, 17}, {"sub_401000", 19, 20}};
    l.globals_first = 9;
    l.globals_last = 10;
    return l;
}

CB_TEST("decompile.cpp_files.a_class_is_its_header_and_its_source", [] {
    std::map<std::string, std::string> files;
    for (auto& [name, text] : by_class(kText, layout(), "game")) files[name] = text;
    CB_CHECK_EQ(files.size(), std::size_t{5});   // game.h, Widget.h, Widget.cpp, game.cpp, game_data.cpp
    const std::string& h = files["game.h"];
    CB_CHECK(h.find("#include \"Widget.h\"") != std::string::npos);
    CB_CHECK(h.find("class Widget {") == std::string::npos);
    CB_CHECK(h.find("extern \"C\" std::uint32_t g10;") != std::string::npos);   // (declared: defined once, in game_data.cpp)
    CB_CHECK(h.find("extern double g20;") != std::string::npos);
    CB_CHECK(h.find("extern \"C\" void sub_401000();") != std::string::npos);
    CB_CHECK(files["Widget.h"].find("namespace Sexy {\nclass Widget {") != std::string::npos);
    const std::string& w = files["Widget.cpp"];
    CB_CHECK(w.starts_with("#include \"game.h\"\n"));
    CB_CHECK(w.find("// draws it\nvoid Sexy::Widget::Draw()") != std::string::npos);
    CB_CHECK(w.find("Widget__Layout") != std::string::npos);   // (a free function named for the class: its file)
    CB_CHECK(files["game.cpp"].find("sub_401000() {") != std::string::npos);
    CB_CHECK(files["game.cpp"].find("#pragma comment") != std::string::npos);
    CB_CHECK(files["game_data.cpp"].find("extern \"C\" std::uint32_t g10 = 5;") != std::string::npos);
    CB_CHECK(files["game_data.cpp"].find("\ndouble g20 = 0.5;") != std::string::npos);
});

CB_TEST("decompile.cpp_files.a_program_without_classes_stays_one_file", [] {
    Layout l = layout();
    l.classes.clear();
    CB_CHECK(by_class(kText, l, "game").empty());
});

}  // namespace
