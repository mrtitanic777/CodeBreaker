#include "core/json.hpp"

#include "core/json_struct.hpp"

#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"

using namespace cb;

// If json_fwd.hpp drifts from the vendored nlohmann header, this fails to compile.
static_assert(std::is_same_v<cb::Json, nlohmann::ordered_json>);
static_assert(std::is_same_v<nlohmann::ordered_json, nlohmann::basic_json<nlohmann::ordered_map>>);

CB_TEST("core.json.parse_and_dump", [] {
    Json j = json::parse(R"({"b": 1, "a": [1, 2.5, "x"], "c": null, "d": true})");
    CB_CHECK_EQ(j["b"].get<int>(), 1);
    CB_CHECK_EQ(j["a"].size(), 3u);
    CB_CHECK_EQ(json::dump(j, json::Style::Compact), R"({"b":1,"a":[1,2.5,"x"],"c":null,"d":true})");   // key order kept
    CB_CHECK_EQ(json::dump(Json::array({1, 2}), json::Style::Pretty), "[\n  1,\n  2\n]");
});

CB_TEST("core.json.parse_errors_are_parse_errors", [] {
    CB_CHECK_THROWS_AS(ParseError, json::parse("{"));
    CB_CHECK_THROWS_AS(ParseError, json::parse(""));
    try {
        (void)json::parse("{\n  \"a\": ,\n}");
    } catch (const ParseError& e) {
        CB_CHECK_EQ(e.line(), 2u);
        CB_CHECK(e.column() > 1);
    }
    Json out;
    CB_CHECK(json::try_parse("[1]", out));
    CB_CHECK(!json::try_parse("[1", out));
});

CB_TEST("core.json.parse_gives_what_nlohmanns_parser_gives", [] {
    std::string many = "{";   // (more members than are looked through one by one, a key among them twice)
    for (int i = 0; i < 40; ++i) many += "\"k" + std::to_string(i % 37) + "\": " + std::to_string(i) + ",";
    many += "\"last\": {}}";
    std::string deep(600, '['), shallow(400, '[');   // (past the depth the quick reader takes, and within it)
    deep += std::string(600, ']');
    shallow += std::string(400, ']');
    for (const std::string& text : {
             std::string("null"), std::string(" [ ] "), std::string("{ }"), std::string("[true,false,null]"), many, deep, shallow,
             std::string(R"({"a":1,"b":{"a":2,"a":[3]},"a":{"x":[{},[],"",0]}})"), std::string(R"({"":"","\u0061":1,"a":2})"),
             std::string("[0,-0,1,-1,9223372036854775807,9223372036854775808,-9223372036854775808,-9223372036854775809,18446744073709551615,18446744073709551616]"),
             std::string("[0.0,-0.0,1.5,1e5,1E+5,1e-5,123456789012345678901234567890,0.1,2.2250738585072014e-308,1.7976931348623157e308,5e-324,1e-400]"),
             std::string(R"(["\"\\\/\b\f\n\r\t","\u00e9\ud83d\ude00","cafÃ© ð","\u0000z"])")}) {
        const Json want = Json::parse(text), got = json::parse(text);
        CB_CHECK(got == want);
        if (text.starts_with("[[")) continue;   // (nlohmann's writer takes 3 KB of stack a level, unoptimized as it is here)
        CB_CHECK_EQ(got.dump(), want.dump());   // (the order of the members and the kinds of the numbers too)
        CB_CHECK(got.flatten().type() == want.flatten().type());
    }
    for (const char* text : {"", " ", "[1,]", "{\"a\":1,}", "[1 2]", "{\"a\" 1}", "{a:1}", "01", "-", "1.", ".5", "1e", "+1", "tru", "nullx", "[1]]", "\"a", "\"\\x\"",
                             "\"\\ud800\"", "\"\\udc00\"", "\"\\u12g4\"", "\"\t\"", "\"\xFF\"", "\"\xC0\x80\"", "\"\xED\xA0\x80\"", "[", "{\"a\":", "// c\n1"}) {
        CB_CHECK(!Json::accept(std::string(text)));
        CB_CHECK_THROWS_AS(ParseError, json::parse(text));
    }
    CB_CHECK_THROWS_AS(nlohmann::json::out_of_range, json::parse("1e999"));
});

CB_TEST("core.json.parse_without_leaves_members_out_at_every_depth", [] {
    const std::vector<std::string_view> out = {"range", "id"};
    const std::string inner = R"({"id":1,"kind":"a","range":{"id":[2],"line":3},"inner":[{"range":4},{"kind":"id"},[{"id":5,"x":"range"}]]})";
    const std::string kept = R"({"kind":"a","inner":[{},{"kind":"id"},[{"x":"range"}]]})";
    CB_CHECK_EQ(json::parse_without(inner, out).dump(), kept);
    CB_CHECK(json::parse_without(inner, {}) == json::parse(inner));
    // nested past the depth the quick reader takes: nlohmann's parser leaves the same out
    CB_CHECK_EQ(json::parse_without(std::string(600, '[') + inner + std::string(600, ']'), out).flatten().begin()->dump(), "\"a\"");
    // what is left out must still be JSON
    CB_CHECK_THROWS_AS(ParseError, json::parse_without(R"({"id": nope})", out));
});

CB_TEST("core.json.python_compatible_layout", [] {
    Json j = json::parse(R"({"name": "café 😀", "n": [1, 2], "f": 1.0, "e": [], "o": {}})");
    CB_CHECK_EQ(json::dump(j, json::Style::PythonCompatible),
                "{\"name\": \"caf\\u00e9 \\ud83d\\ude00\", \"n\": [1, 2], \"f\": 1.0, \"e\": [], \"o\": {}}");   // non-ASCII is escaped
    Json p = json::parse(R"({"a": [1, {"b": 2}]})");
    CB_CHECK_EQ(json::dump(p, json::Style::PythonCompatiblePretty),
                "{\n  \"a\": [\n    1,\n    {\n      \"b\": 2\n    }\n  ]\n}");
    CB_CHECK_EQ(json::dump(Json("tab\tquote\"\n"), json::Style::PythonCompatible), R"("tab\tquote\"\n")");
});

CB_TEST("core.json.file_roundtrip", [] {
    fs::ScopedTempDir dir("cbjson");
    Json j = Json::object();
    j["z"] = 1;
    j["a"] = "caf\xC3\xA9";
    json::save(dir.path() / "x" / "doc.json", j);
    Json back = json::load(dir.path() / "x" / "doc.json");
    CB_CHECK_EQ(back["a"].get<std::string>(), "caf\xC3\xA9");
    CB_CHECK_EQ(json::dump(back, json::Style::Compact), json::dump(j, json::Style::Compact));
    CB_CHECK_THROWS_AS(NotFoundError, json::load(dir.path() / "missing.json"));
    fs::write_text(dir.path() / "bad.json", "{oops");
    try {
        (void)json::load(dir.path() / "bad.json");
        CB_CHECK(false);
    } catch (const ParseError& e) {
        CB_CHECK(e.file().find("bad.json") != std::string::npos);
    }
    fs::write_text(dir.path() / "bom.json", "\xEF\xBB\xBF{\"ok\": true}");
    CB_CHECK(json::load(dir.path() / "bom.json")["ok"].get<bool>());
});

namespace {
struct Point {
    int x = 0;
    int y = 0;
};
CB_JSON_STRUCT(Point, x, y)
}  // namespace

CB_TEST("core.json.typed_struct_edge", [] {
    Point p = json::parse(R"({"x": 3, "y": -4})").get<Point>();
    CB_CHECK_EQ(p.x, 3);
    CB_CHECK_EQ(p.y, -4);
    CB_CHECK_EQ(json::dump(Json(p), json::Style::Compact), R"({"x":3,"y":-4})");
});
