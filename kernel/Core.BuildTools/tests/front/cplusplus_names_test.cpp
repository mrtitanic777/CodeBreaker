// Tests of C++'s linker names (build/front/cplusplus/names.hpp). Every name expected here is what the three compilers
// gave the declaration beside it.
#include "build/front/cplusplus/names.hpp"

#include <string>
#include <vector>

#include "core/testing.hpp"

namespace cb::build::front::cplusplus::decorated {
namespace {

using enum Compiler;
constexpr Qualifiers kConst{.constant = true}, kVolatile{.changing = true}, kBoth{.constant = true, .changing = true};

TypeRef integer(Qualifiers q = {}, Reach reach = Reach::Near) {
    return make::basic(Basic::Int, q, reach);
}
TypeRef character(Qualifiers q = {}, Reach reach = Reach::Near) {
    return make::basic(Basic::Char, q, reach);
}
TypeRef nothing() {
    return make::basic(Basic::Void);
}
TypeRef structure(const char* name, Qualifiers q = {}, Reach reach = Reach::Near) {
    return make::named(Tag::Struct, {name}, q, reach);
}
TypeRef klass(const char* name, Qualifiers q = {}, Reach reach = Reach::Near) {
    return make::named(Tag::Class, {name}, q, reach);
}
TypeRef enumeration(Qualifiers q = {}, Reach reach = Reach::Near) {
    return make::named(Tag::Enum, {"E"}, q, reach);
}
TypeRef to(TypeRef t, Qualifiers q = {}) {
    return make::pointer(std::move(t), q);
}
TypeRef function(std::vector<TypeRef> parameters, TypeRef result = nothing()) {
    return make::function({.result = std::move(result), .parameters = std::move(parameters)});
}
TypeRef method(std::vector<TypeRef> parameters, TypeRef result, Qualifiers self = {}) {
    return make::function({.result = std::move(result),
                           .parameters = std::move(parameters),
                           .convention = Convention::Thiscall,
                           .self = self});
}

std::string global(const char* name, std::vector<TypeRef> parameters, TypeRef result = nothing(),
                   Compiler compiler = Visual40) {
    return function_name({.name = {name},
                          .type = {.result = std::move(result), .parameters = std::move(parameters)},
                          .member = {},
                          .thunk = {}},
                         compiler);
}
std::string variable(const char* name, TypeRef type, Compiler compiler = Visual40) {
    return data_name({.name = {name}, .type = std::move(type)}, compiler);
}

struct Asked {
    Special special = Special::None;
    const char* name = nullptr;
    std::vector<TypeRef> parameters = {};
    TypeRef result = {};
    Member member = {};
    Qualifiers self = {};
    std::optional<Thunk> thunk = {};
};
std::string member(const char* owner, const Asked& a, bool sixteen = false) {
    Name name{owner};
    if (a.name != nullptr) name.push_back(a.name);
    const Convention convention = sixteen                                 ? Convention::Pascal
                                  : a.member.kind == Member::Kind::Static ? Convention::Cdecl
                                                                          : Convention::Thiscall;
    const Reach reach = sixteen ? Reach::Far : Reach::Near;
    return function_name({.name = name,
                          .special = a.special,
                          .type = {.result = a.result,
                                   .parameters = a.parameters,
                                   .convention = convention,
                                   .reach = reach,
                                   .self = a.self,
                                   .self_reach = reach},
                          .member = a.member,
                          .thunk = a.thunk},
                         sixteen ? Visual152 : Visual40);
}

CB_TEST("front.cplusplus.names.numbers_pointers_and_references", [] {
    std::vector<TypeRef> all;
    for (const Basic b :
         {Basic::Char, Basic::SignedChar, Basic::UnsignedChar, Basic::Short, Basic::UnsignedShort, Basic::Int,
          Basic::UnsignedInt, Basic::Long, Basic::UnsignedLong, Basic::Float, Basic::Double, Basic::LongDouble})
        all.push_back(make::basic(b));
    CB_CHECK_EQ(global("b1", all), "?b1@@YAXDCEFGHIJKMNO@Z");
    CB_CHECK_EQ(
        global("i64", {make::basic(Basic::Int64), make::basic(Basic::UnsignedInt64)}, make::basic(Basic::Int64)),
        "?i64@@YA_J_J_K@Z");
    CB_CHECK_EQ(global("v0", {}), "?v0@@YAXXZ");
    CB_CHECK_EQ(function_name({.name = {"v3"},
                               .type = {.result = nothing(), .parameters = {integer()}, .open_ended = true},
                               .member = {},
                               .thunk = {}},
                              Visual20),
                "?v3@@YAXHZZ");
    CB_CHECK_EQ(function_name({.name = {"v2"},
                               .type = {.result = nothing(), .parameters = {}, .open_ended = true},
                               .member = {},
                               .thunk = {}},
                              Visual20),
                "?v2@@YAXZZ");
    CB_CHECK_EQ(global("p1", {to(character()), to(character(kConst)), to(character(kVolatile)), to(character(kBoth)),
                              to(character(), kConst), to(character(kConst), kConst)}),
                "?p1@@YAXPADPBDPCDPDDQADQBD@Z");
    CB_CHECK_EQ(global("p2", {to(to(character())), to(to(character(kConst))), to(to(character(), kConst)),
                              to(to(character(kConst), kConst)), to(nothing()), to(make::basic(Basic::Void, kConst))}),
                "?p2@@YAXPAPADPAPBDPBQADPBQBDPAXPBX@Z");
    CB_CHECK_EQ(global("r1", {make::reference(integer()), make::reference(integer(kConst)),
                              make::reference(structure("S")), make::reference(structure("S", kConst)),
                              make::reference(to(character())), make::reference(to(character(), kConst))}),
                "?r1@@YAXAAHABHAAUS@@ABU1@AAPADABQAD@Z");
});

CB_TEST("front.cplusplus.names.classes_enums_and_what_is_written_once", [] {
    const TypeRef s = structure("S"), c = klass("C"), u = make::named(Tag::Union, {"U"}), e = enumeration();
    CB_CHECK_EQ(global("c1", {s, to(s), make::reference(s), to(c), u, to(u), e, to(e), to(structure("S", kConst)),
                              to(enumeration(kConst))}),
                "?c1@@YAXUS@@PAU1@AAU1@PAVC@@TU@@PAT3@W4E@@PAW44@PBU1@PBW44@@Z");
    CB_CHECK_EQ(
        global("back", {to(s), to(s), to(c), to(c), to(integer()), to(integer()), character(), character(), e, e}),
        "?back@@YAXPAUS@@0PAVC@@1PAH2DDW4E@@3@Z");
    CB_CHECK_EQ(global("i1", {s, structure("S", kConst), s}), "?i1@@YAXUS@@U1@0@Z");
    CB_CHECK_EQ(global("i2", {e, enumeration(kConst)}), "?i2@@YAXW4E@@W41@@Z");
    CB_CHECK_EQ(global("i4", {to(integer()), to(integer(), kConst), to(integer()), to(integer(), kConst)}),
                "?i4@@YAXPAHQAH01@Z");
    // (what a function argument's own arguments are counts, before the function itself)
    CB_CHECK_EQ(global("nest", {to(function({to(s)})), to(s), to(function({to(s)}))}), "?nest@@YAXP6AXPAUS@@@Z01@Z");
    // (after ten names and ten types all are written out)
    std::vector<TypeRef> many;
    const std::vector<std::string> names{"X10", "X11", "X12", "X13", "X14", "X15",
                                         "X16", "X17", "X18", "X19", "X20", "X21"};
    for (const std::string& n : names) many.push_back(to(structure(n.c_str())));
    for (const int again : {0, 7, 8, 9, 10, 11}) many.push_back(many[static_cast<std::size_t>(again)]);
    CB_CHECK_EQ(global("many", many), "?many@@YAXPAUX10@@PAUX11@@PAUX12@@PAUX13@@PAUX14@@PAUX15@@PAUX16@@PAUX17@@"
                                      "PAUX18@@PAUX19@@PAUX20@@PAUX21@@0789PAUX20@@PAUX21@@@Z");
});

CB_TEST("front.cplusplus.names.results", [] {
    const TypeRef s = structure("S");
    CB_CHECK_EQ(global("rs", {}, s), "?rs@@YA?AUS@@XZ");
    CB_CHECK_EQ(global("rcs", {}, structure("S", kConst)), "?rcs@@YA?BUS@@XZ");
    CB_CHECK_EQ(global("re", {}, enumeration()), "?re@@YA?AW4E@@XZ");
    CB_CHECK_EQ(global("rci", {}, integer(kConst)), "?rci@@YA?BHXZ");
    CB_CHECK_EQ(global("rcp", {}, to(character(), kConst)), "?rcp@@YAQADXZ");
    CB_CHECK_EQ(global("rr", {make::reference(s)}, make::reference(s)), "?rr@@YAAAUS@@AAU1@@Z");
    CB_CHECK_EQ(global("rpf", {}, to(function({integer(), character()}, integer()))), "?rpf@@YAP6AHHD@ZXZ");
});

CB_TEST("front.cplusplus.names.arrays_and_functions_as_arguments_differ_between_the_compilers", [] {
    const TypeRef three = make::array(integer(), 3), open = make::array(integer(), 0), two = make::array(three, 2);
    CB_CHECK_EQ(global("a1", {open, three, two, to(three), to(two)}, nothing(), Visual40),
                "?a1@@YAXQAH0QAY02HPAY02HPAY112H@Z");
    CB_CHECK_EQ(global("a1", {open, three, two, to(three), to(two)}, nothing(), Visual20),
                "?a1@@YAXQAHQAHQAY02HPAY02HPAY112H@Z");
    CB_CHECK_EQ(global("ab", {make::array(integer(), 12), to(make::array(integer(), 11)),
                              to(make::array(make::array(integer(), 1), 100))}),
                "?ab@@YAXQAHPAY0L@HPAY1GE@0H@Z");
    CB_CHECK_EQ(global("j1", {to(three), to(make::array(integer(), 3, kConst)), to(three)}), "?j1@@YAXPAY02HPBY02H0@Z");
    const TypeRef f = function({integer()}, integer());
    CB_CHECK_EQ(global("i8", {to(f), f}, nothing(), Visual40), "?i8@@YAXP6AHH@ZP6AHH@Z@Z");
    CB_CHECK_EQ(global("i8", {to(f), f}, nothing(), Visual20), "?i8@@YAXP6AHH@Z0@Z");
});

CB_TEST("front.cplusplus.names.pointers_to_members", [] {
    const TypeRef pm = make::member_pointer({"S"}, method({integer()}, nothing())),
                  pd = make::member_pointer({"S"}, integer());
    CB_CHECK_EQ(global("m1", {pm, pd, to(pm), pd}, nothing(), Visual40), "?m1@@YAXP8S@@AEXH@ZPQ1@HPAP81@AEXH@Z1@Z");
    CB_CHECK_EQ(global("m1", {pm, pd, to(pm), pd}, nothing(), Visual20), "?m1@@YAXP8S@@EXH@ZPQ1@HPAP81@EXH@Z1@Z");
    CB_CHECK_EQ(global("cmp", {make::member_pointer({"S"}, method({integer()}, integer(), kConst)),
                               make::member_pointer({"S"}, method({integer()}, integer(), kVolatile))}),
                "?cmp@@YAXP8S@@BEHH@ZP81@CEHH@Z@Z");
    CB_CHECK_EQ(global("eleven", {pd, make::member_pointer({"S"}, integer(kConst))}), "?eleven@@YAXPQS@@HPR1@H@Z");
    CB_CHECK_EQ(variable("g15", pm), "?g15@@3P8S@@AEXH@ZQ1@");
    CB_CHECK_EQ(variable("g16", pd), "?g16@@3PQS@@HQ1@");
});

CB_TEST("front.cplusplus.names.variables", [] {
    CB_CHECK_EQ(variable("g1", integer()), "?g1@@3HA");
    CB_CHECK_EQ(variable("g8", integer(kVolatile)), "?g8@@3HC");
    CB_CHECK_EQ(variable("g5", to(character(kConst))), "?g5@@3PBDB");
    CB_CHECK_EQ(variable("g18", to(to(character(kConst), kConst))), "?g18@@3PBQBDB");
    CB_CHECK_EQ(variable("g26", to(integer(), kVolatile)), "?g26@@3RAHA");
    CB_CHECK_EQ(variable("g10", structure("S", kConst)), "?g10@@3US@@B");
    CB_CHECK_EQ(variable("g17", make::reference(structure("S"))), "?g17@@3AAUS@@A");
    CB_CHECK_EQ(variable("g14", to(function({integer(), character()}, integer()))), "?g14@@3P6AHHD@ZA");
    const TypeRef three = make::array(integer(), 3), texts = make::array(to(character(), kConst), 2);
    CB_CHECK_EQ(variable("g11", three, Visual40), "?g11@@3PAHA");
    CB_CHECK_EQ(variable("g11", three, Visual20), "?g11@@3QAHA");
    CB_CHECK_EQ(variable("g12", make::array(three, 2), Visual40), "?g12@@3PAY02HA");
    CB_CHECK_EQ(variable("g23", texts, Visual40), "?g23@@3PBQADB");
    CB_CHECK_EQ(variable("g23", texts, Visual20), "?g23@@3QBQADB");
    CB_CHECK_EQ(variable("g23", texts, Visual152), "?g23@@3QAPADA");
    CB_CHECK_EQ(data_name({.name = {"K", "scd"}, .type = integer(kConst), .kind = Data::Kind::PublicMember}, Visual40),
                "?scd@K@@2HB");
    CB_CHECK_EQ(
        data_name({.name = {Part(Local{"?loc@@YAHH@Z", 2}), "x"}, .type = integer(), .kind = Data::Kind::LocalStatic},
                  Visual40),
        "?x@?2??loc@@YAHH@Z@4HA");
});

CB_TEST("front.cplusplus.names.members", [] {
    const TypeRef k = klass("K"), self = make::reference(k), other = make::reference(klass("K", kConst));
    CB_CHECK_EQ(member("K", {.special = Special::Constructor}), "??0K@@QAE@XZ");
    CB_CHECK_EQ(member("K", {.special = Special::Constructor, .parameters = {other}}), "??0K@@QAE@ABV0@@Z");
    CB_CHECK_EQ(member("K", {.special = Special::Destructor, .member = {Access::Public, Member::Kind::Virtual}}),
                "??1K@@UAE@XZ");
    CB_CHECK_EQ(member("K", {.special = Special::Assign, .parameters = {other}, .result = self}),
                "??4K@@QAEAAV0@ABV0@@Z");
    CB_CHECK_EQ(member("K", {.special = Special::Plus, .parameters = {other}, .result = k}), "??HK@@QAE?AV0@ABV0@@Z");
    CB_CHECK_EQ(member("K", {.special = Special::DivideAssign, .parameters = {integer()}, .result = self}),
                "??_0K@@QAEAAV0@H@Z");
    CB_CHECK_EQ(member("K", {.special = Special::XorAssign, .parameters = {integer()}, .result = self}),
                "??_6K@@QAEAAV0@H@Z");
    CB_CHECK_EQ(member("K", {.special = Special::Conversion, .result = to(character(kConst)), .self = kConst}),
                "??BK@@QBEPBDXZ");
    CB_CHECK_EQ(member("K", {.name = "vcpr",
                             .result = integer(),
                             .member = {Access::Protected, Member::Kind::Virtual},
                             .self = kConst}),
                "?vcpr@K@@MBEHXZ");
    CB_CHECK_EQ(
        member("K", {.name = "pri", .parameters = {integer()}, .result = integer(), .member = {Access::Private}}),
        "?pri@K@@AAEHH@Z");
    CB_CHECK_EQ(member("K", {.name = "spri",
                             .parameters = {integer()},
                             .result = integer(),
                             .member = {Access::Private, Member::Kind::Static}}),
                "?spri@K@@CAHH@Z");
    CB_CHECK_EQ(member("K", {.name = "spr",
                             .parameters = {integer()},
                             .result = integer(),
                             .member = {Access::Protected, Member::Kind::Static}}),
                "?spr@K@@KAHH@Z");
    CB_CHECK_EQ(member("K", {.special = Special::New,
                             .parameters = {make::basic(Basic::UnsignedInt)},
                             .result = to(nothing()),
                             .member = {Access::Public, Member::Kind::Static}}),
                "??2K@@SAPAXI@Z");
    const Name inner{"K", "In"}, deep{"K", "In", "Deep"};
    CB_CHECK_EQ(
        function_name({.name = {"K", "In", "Deep", "g"},
                       .type = {.result = nothing(),
                                .parameters = {k, make::named(Tag::Struct, inner), make::named(Tag::Struct, deep)},
                                .convention = Convention::Thiscall},
                       .member = Member{},
                       .thunk = {}},
                      Visual40),
        "?g@Deep@In@K@@QAEXV3@U23@U123@@Z");
    CB_CHECK_EQ(function_name({.name = {},
                               .special = Special::Equal,
                               .type = {.result = integer(), .parameters = {other, other}},
                               .member = {},
                               .thunk = {}},
                              Visual40),
                "??8@YAHABVK@@0@Z");
});

CB_TEST("front.cplusplus.names.what_the_compiler_makes_for_a_class", [] {
    const std::vector<TypeRef> flags{make::basic(Basic::UnsignedInt)};
    const Member open{Access::Public, Member::Kind::Virtual};
    CB_CHECK_EQ(member("M", {.special = Special::VectorDeletingDestructor,
                             .parameters = flags,
                             .result = to(nothing()),
                             .member = open}),
                "??_EM@@UAEPAXI@Z");
    CB_CHECK_EQ(member("M", {.special = Special::ScalarDeletingDestructor,
                             .parameters = flags,
                             .result = to(nothing()),
                             .member = open}),
                "??_GM@@UAEPAXI@Z");
    CB_CHECK_EQ(member("M", {.special = Special::VectorDeletingDestructor,
                             .parameters = flags,
                             .result = to(nothing()),
                             .member = open,
                             .thunk = Thunk{.by = 4}}),
                "??_EM@@W3AEPAXI@Z");
    CB_CHECK_EQ(member("V", {.special = Special::VirtualBaseDestructor, .result = nothing()}), "??_DV@@QAEXXZ");
    CB_CHECK_EQ(member("V", {.name = "p2",
                             .parameters = {integer()},
                             .result = integer(),
                             .member = {Access::Protected, Member::Kind::Virtual},
                             .thunk = Thunk{.by = 4, .displacement = -4}}),
                "?p2@V@@$2PPPPPPPM@3AEHH@Z");
    CB_CHECK_EQ(function_name({.name = {},
                               .special = Special::VectorConstructorIterator,
                               .type = {.result = nothing(),
                                        .parameters = {to(nothing()), make::basic(Basic::UnsignedInt), integer(),
                                                       to(make::function({.result = to(nothing()),
                                                                          .parameters = {to(nothing())},
                                                                          .convention = Convention::Thiscall}))},
                                        .convention = Convention::Stdcall},
                               .member = {},
                               .thunk = {}},
                              Visual40),
                "??_H@YGXPAXIHP6EPAX0@Z@Z");
    CB_CHECK_EQ(virtual_table_name({"K"}, {}, Visual40), "??_7K@@6B@");
    CB_CHECK_EQ(virtual_table_name({"W2"}, {{"P"}, {"VV"}}, Visual40), "??_7W2@@6BP@@VV@@@");
    CB_CHECK_EQ(virtual_table_name({"M"}, {{"M1"}}, Visual152, Reach::Far), "??_7M@@6FM1@@@");
    CB_CHECK_EQ(virtual_base_table_name({"V"}, {}, Visual40), "??_8V@@7B@");
    CB_CHECK_EQ(virtual_call_name(0), "??_9@$BA@A");
    CB_CHECK_EQ(virtual_call_name(16, true, true, true), "??_9@$BBA@H");
    CB_CHECK_EQ(virtual_call_name(6, false, true, true), "??_9@$B5D");
    CB_CHECK_EQ(virtual_call_name(12, true, false), "??_9@$BM@E");
    CB_CHECK_EQ(virtual_call_name(4, true, false, true), "??_9@$B3F");
});

CB_TEST("front.cplusplus.names.sixteen_bits_tell_near_from_far", [] {
    const Member open{Access::Public, Member::Kind::Virtual};
    const TypeRef k = make::reference(klass("K", kConst, Reach::Far));
    CB_CHECK_EQ(member("K", {.special = Special::Constructor, .parameters = {k}}, true), "??0K@@REC@AFV0@@Z");
    CB_CHECK_EQ(member("K", {.name = "cp", .parameters = {integer()}, .result = integer(), .self = kConst}, true),
                "?cp@K@@RFCHH@Z");
    CB_CHECK_EQ(member("V",
                       {.name = "r2",
                        .parameters = {integer()},
                        .result = integer(),
                        .member = open,
                        .thunk = Thunk{.displacement = -2}},
                       true),
                "?r2@V@@$5PPPPPPPO@A@ECHH@Z");
    CB_CHECK_EQ(member("D",
                       {.special = Special::VectorDeletingDestructor,
                        .parameters = {make::basic(Basic::UnsignedInt)},
                        .result = to(make::basic(Basic::Void, {}, Reach::Far)),
                        .member = open,
                        .thunk = Thunk{.by = 6}},
                       true),
                "??_ED@@X5ECPEXI@Z");
    const auto far_function = [](Convention c, TypeRef result) {
        return make::function({.result = std::move(result),
                               .parameters = {integer()},
                               .convention = c,
                               .reach = Reach::Far,
                               .self_reach = Reach::Far});
    };
    CB_CHECK_EQ(variable("h12", to(far_function(Convention::Cdecl, nothing())), Visual152), "?h12@@3P7AXH@ZE");
    CB_CHECK_EQ(variable("h14", to(far_function(Convention::Pascal, nothing())), Visual152), "?h14@@3P7CXH@ZE");
    CB_CHECK_EQ(variable("g15", make::member_pointer({"S"}, far_function(Convention::Pascal, nothing())), Visual152),
                "?g15@@3P9S@@CXH@ZU1@");
    CB_CHECK_EQ(variable("h5", integer({}, Reach::Far), Visual152), "?h5@@3HE");
    CB_CHECK_EQ(variable("h9", to(integer(kConst, Reach::Huge)), Visual152), "?h9@@3PJHJ");
    CB_CHECK_EQ(variable("h11", to(make::pointer(integer(), {}, Reach::Far)), Visual152), "?h11@@3PEPAHE");
    CB_CHECK_EQ(variable("g13", make::array(integer(kConst, Reach::Huge), 2), Visual152), "?g13@@3QJHJ");
    CB_CHECK_EQ(
        function_name({.name = {"rcs"},
                       .type = {.result = structure("S", kConst, Reach::Far), .parameters = {}, .reach = Reach::Far},
                       .member = {},
                       .thunk = {}},
                      Visual152),
        "?rcs@@ZA?FUS@@XZ");
});

CB_TEST("front.cplusplus.names.templates_and_namespaces", [] {
    const auto one = [](TypeRef t) { return make::named(Tag::Struct, {Part("T1", {{std::move(t)}})}); };
    const TypeRef sized = make::named(Tag::Struct, {Part("T2", {{character()}, {std::int64_t{1000}}})}),
                  s = structure("S");
    CB_CHECK_EQ(
        global("args", {one(integer()), to(one(integer())), to(one(s)), make::reference(one(s)), to(sized), s, to(s)}),
        "?args@@YAXU?$T1@H@@PAU1@PAU?$T1@US@@@@AAU2@PAU?$T2@D$0DOI@@@US@@PAU4@@Z");
    const auto f_of = [](Part made, std::vector<TypeRef> parameters = {}) {
        return function_name(
            {.name = {std::move(made), "f"},
             .type = {.result = integer(), .parameters = std::move(parameters), .convention = Convention::Thiscall},
             .member = Member{},
             .thunk = {}},
            Visual40);
    };
    CB_CHECK_EQ(f_of(Part("T1", {{one(integer())}}), {one(integer())}), "?f@?$T1@U?$T1@H@@@@QAEHU?$T1@H@@@Z");
    CB_CHECK_EQ(f_of(Part("T1", {{make::array(integer(), 3)}}), {make::array(integer(), 3)}),
                "?f@?$T1@$$BY02H@@QAEHQAH@Z");
    CB_CHECK_EQ(f_of(Part("TN", {{std::int64_t{-20}}})), "?f@?$TN@$0?BE@@@QAEHXZ");
    CB_CHECK_EQ(f_of(Part("TU", {{std::int64_t{0xFFFFFFFF}}})), "?f@?$TU@$0?0@@QAEHXZ");
    CB_CHECK_EQ(f_of(Part("TP", {{Address{"?gx@@3HA"}}})), "?f@?$TP@$1?gx@@3HA@@QAEHXZ");
    const TypeRef a = make::named(Tag::Struct, {"N", "A"}), b = make::named(Tag::Struct, {"N", "M2", "B"});
    CB_CHECK_EQ(function_name({.name = {"N", "M2", "g"},
                               .type = {.result = nothing(), .parameters = {a, b, to(a)}},
                               .member = {},
                               .thunk = {}},
                              Visual40),
                "?g@M2@N@@YAXUA@2@UB@12@PAU32@@Z");
});

CB_TEST("front.cplusplus.names.types_kept_for_exceptions_and_typeid", [] {
    const TypeRef t = structure("T"), text = to(character()), mi = structure("MI"), s2 = structure("S2");
    CB_CHECK_EQ(type_descriptor_name(t, Visual40), "??_R0?AUT@@@8");
    CB_CHECK_EQ(type_descriptor_name(t, Visual20), "_.?AUT@@");
    CB_CHECK_EQ(type_descriptor_name(integer(), Visual40), "??_R0H@8");
    CB_CHECK_EQ(kept_type_name(t, Visual40), ".?AUT@@");
    // An array or a function itself is marked, in a template's arguments too.
    const TypeRef texts = make::array(to(character(), kConst), 3), number = function({integer()}, integer());
    CB_CHECK_EQ(kept_type_name(texts, Visual40), ".$$BY02QAD");
    CB_CHECK_EQ(type_descriptor_name(number, Visual40), "??_R0$$A6AHH@Z@8");
    CB_CHECK_EQ(kept_type_name(to(number), Visual40), ".P6AHH@Z");
    CB_CHECK_EQ(kept_type_name(make::named(Tag::Struct, {Part("V", {{number}})}), Visual40), ".?AU?$V@$$A6AHH@Z@@");
    CB_CHECK_EQ(catchable_type_name(t, 16, {}, Copying::Constructor, Visual40), "__CT??_R0?AUT@@@8T::T16");
    CB_CHECK_EQ(catchable_type_name(t, 16, {}, Copying::Constructor, Visual20), "__CT.?AUT@@T::T16");
    CB_CHECK_EQ(catchable_type_name(s2, 8, {.member = 0, .table = 12, .entry = 4}, Copying::Constructor, Visual40),
                "__CT??_R0?AUS2@@@8S2::S280124");
    CB_CHECK_EQ(catchable_type_name(text, 4, {}, Copying::Bytes, Visual40), "__CT??_R0PAD@84");
    CB_CHECK_EQ(catchable_type_name(structure("Cd"), 4, {}, Copying::Closure, Visual40),
                "__CT??_R0?AUCd@@@8__copy_ctor_closure4");
    CB_CHECK_EQ(catchable_types_name(mi, 5, Visual40), "__CTA5?AUMI@@");
    CB_CHECK_EQ(catchable_types_name(text, 2, Visual20), "__CTA2.PAD");
    CB_CHECK_EQ(throw_record_name(text, 2, kConst, Visual40), "__TI2CPAD");
    CB_CHECK_EQ(throw_record_name(to(structure("S")), 2, kBoth, Visual20), "__TI2CV.PAUS@@");
    CB_CHECK_EQ(base_class_descriptor_name({"S2"}, {.member = 0, .table = 12, .entry = 4}, 16), "??_R1A@M@3BA@S2@@8");
    CB_CHECK_EQ(base_class_descriptor_name({"MI"}, {}, 0), "??_R1A@?0A@A@MI@@8");
    CB_CHECK_EQ(base_class_array_name({"MI"}), "??_R2MI@@8");
    CB_CHECK_EQ(class_hierarchy_name({"MI"}), "??_R3MI@@8");
    CB_CHECK_EQ(object_locator_name({"MI"}, {{"VB"}}), "??_R4MI@@6BVB@@@");
});

CB_TEST("front.cplusplus.names.based_addresses", [] {
    const auto based = [](Base::Kind kind, Name name = {}, Qualifiers q = {}) {
        return to(make::based(character(q), {.kind = kind, .name = std::move(name)}));
    };
    const auto taking = [](std::vector<TypeRef> parameters, Compiler compiler) {
        return function_name({.name = {"f"}, .type = {.result = nothing(), .parameters = std::move(parameters)}},
                             compiler);
    };
    using enum Base::Kind;
    CB_CHECK_EQ(taking({based(SegmentOf), based(Void), based(Self)}, Visual152), "?f@@YAXPM6DPM0DPM1D@Z");
    CB_CHECK_EQ(taking({based(Pointer, {"fp"}, kConst)}, Visual152), "?f@@YAXPN3D@Z");
    CB_CHECK_EQ(taking({based(Segment, {"_DATA"}), based(Segment, {"_CODE"})}, Visual152),
                "?f@@YAXPM7_DATA@DPM7_CODE@D@Z");
    CB_CHECK_EQ(taking({based(Pointer, {"fp"}), based(Pointer, {"fp"}, kConst)}, Visual40), "?f@@YAXPM2fp@@DPN21@D@Z");
    CB_CHECK_EQ(taking({based(Pointer, {"fp"})}, Visual20), "?f@@YAXPM2D@Z");
    CB_CHECK_EQ(taking({make::basic(Basic::Segment)}, Visual152), "?f@@YAXL@Z");
    CB_CHECK_EQ(data_name({.name = {"b5"}, .type = based(Pointer, {"fp"})}, Visual40), "?b5@@3PM2fp@@DM21@");
    CB_CHECK_EQ(data_name({.name = {"b3"}, .type = based(Segment, {"_CODE"})}, Visual152), "?b3@@3PM7_CODE@DM71");
});

CB_TEST("front.cplusplus.names.statics_of_a_c_function", [] {
    CB_CHECK_EQ(
        data_name({.name = {Part(Local{c_function_part("cf"), 1}), "cs"}, .kind = Data::Kind::LocalOfC}, Visual40),
        "?cs@?1??cf@@9@9");
});

CB_TEST("front.cplusplus.names.extern_c", [] {
    CB_CHECK_EQ(c_name("fun", Visual40), "_fun");
    CB_CHECK_EQ(c_name("fun", Visual40, Convention::Stdcall, 8), "_fun@8");
    CB_CHECK_EQ(c_name("fun", Visual40, Convention::Fastcall, 8), "@fun@8");
    CB_CHECK_EQ(c_name("fun", Visual152, Convention::Pascal), "FUN");
    CB_CHECK_EQ(c_name("fun", Visual152), "_fun");
});

} // namespace
} // namespace cb::build::front::cplusplus::decorated
