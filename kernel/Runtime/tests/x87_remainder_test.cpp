// cb-unity: alone (file-local names that other files in a batch also use)
// The x87's remainders (core/x87_remainder.hpp): what a processor gave for these pairs, drawn at random and among them zeros, infinities, numbers too small for the
// format's first bit and what is no number. 20 million pairs were compared with the same processor when this was written; these are kept.
#include <cstring>
#include <string>

#include "core/testing.hpp"
#include "core/unicorn_api.hpp"
#include "core/x87_remainder.hpp"

using namespace cb;

namespace {

struct Register {
    std::uint16_t top;
    std::uint64_t mantissa;

    x87::Extended bytes() const {
        x87::Extended e{};
        std::memcpy(e.data(), &mantissa, 8);
        std::memcpy(e.data() + 8, &top, 2);
        return e;
    }
};
struct Recorded {
    bool nearest;   // FPREM1
    Register x, y, value;
    std::uint16_t status;   // its bits 0 (invalid), 1 (denormal), and the condition bits
};
constexpr Recorded kRecorded[] = {
    {true, {0x0000, 0x0000000000000000}, {0x0000, 0x0000000000000000}, {0xffff, 0xc000000000000000}, 0x0001},
    {false, {0x7fff, 0x8000000000000000}, {0x7fff, 0x0000000000000000}, {0xffff, 0xc000000000000000}, 0x0001},
    {true, {0x7fff, 0x8000000000000000}, {0x7fff, 0x0000000000000000}, {0xffff, 0xc000000000000000}, 0x0001},
    {false, {0xffff, 0xc000000000000005}, {0x7fff, 0x0000000000000005}, {0xffff, 0xc000000000000000}, 0x0001},
    {true, {0xffff, 0xc000000000000005}, {0x7fff, 0x0000000000000005}, {0xffff, 0xc000000000000000}, 0x0001},
    {false, {0x8000, 0x4000000000000000}, {0x3fff, 0x0000000000000005}, {0xffff, 0xc000000000000000}, 0x0001},
    {true, {0x8000, 0x4000000000000000}, {0x3fff, 0x0000000000000005}, {0xffff, 0xc000000000000000}, 0x0001},
    {false, {0x3fff, 0x8000000000000000}, {0x7ffe, 0xffffffffffffffff}, {0x3fff, 0x8000000000000000}, 0x0000},
    {true, {0x3fff, 0x8000000000000000}, {0x7ffe, 0xffffffffffffffff}, {0x3fff, 0x8000000000000000}, 0x0000},
    {false, {0x3fff, 0x0000000000000005}, {0x4000, 0xc000000000000000}, {0xffff, 0xc000000000000000}, 0x0001},
    {true, {0x3fff, 0x0000000000000005}, {0x4000, 0xc000000000000000}, {0xffff, 0xc000000000000000}, 0x0001},
    {false, {0x8032, 0xd0795f93495aa618}, {0x8000, 0x0000000000000385}, {0x8008, 0xfc98600000000000}, 0x0402},
    {true, {0x8032, 0xd0795f93495aa618}, {0x8000, 0x0000000000000385}, {0x8008, 0xfc98600000000000}, 0x0402},
    {false, {0xd5db, 0xcff61ed6baa91eb0}, {0xd5d3, 0xed970a1f99231623}, {0xd5d0, 0x8fafd8a5535a8b00}, 0x0000},
    {true, {0xd5db, 0xcff61ed6baa91eb0}, {0xd5d3, 0xed970a1f99231623}, {0xd5d0, 0x8fafd8a5535a8b00}, 0x0000},
    {false, {0xac58, 0xf36cb7ad2ffe805a}, {0xac2a, 0x9ec6bd7f26752960}, {0xac27, 0xbac8baa27f81a400}, 0x0100},
    {true, {0xac58, 0xf36cb7ad2ffe805a}, {0xac2a, 0x9ec6bd7f26752960}, {0xac27, 0xbac8baa27f81a400}, 0x0100},
    {false, {0x9a8a, 0xedf598e8e7f6c771}, {0x1a88, 0xedf598e8e7f6c76f}, {0x9a4c, 0x8000000000000000}, 0x0100},
    {true, {0x9a8a, 0xedf598e8e7f6c771}, {0x1a88, 0xedf598e8e7f6c76f}, {0x9a4c, 0x8000000000000000}, 0x0100},
    {false, {0xf6f7, 0x823df527ae754e55}, {0xf6f8, 0x823df527ae754e57}, {0xf6f7, 0x823df527ae754e55}, 0x0000},
    {true, {0xf6f7, 0x823df527ae754e55}, {0xf6f8, 0x823df527ae754e57}, {0xf6f7, 0x823df527ae754e55}, 0x0000},
    {false, {0x5801, 0xaae50c73dc7400ae}, {0x5796, 0xdaac7f327fac847c}, {0x57d6, 0xc186d23e43255ff8}, 0x0400},
    {true, {0x5801, 0xaae50c73dc7400ae}, {0x5796, 0xdaac7f327fac847c}, {0x57d6, 0xc186d23e43255ff8}, 0x0400},
    {false, {0x23c8, 0x916a66bf78800000}, {0x23b6, 0x8bbc003b399f45aa}, {0x23b3, 0x887ace6f832d8360}, 0x4000},
    {true, {0x23c8, 0x916a66bf78800000}, {0x23b6, 0x8bbc003b399f45aa}, {0x23b3, 0x887ace6f832d8360}, 0x4000},
    {false, {0x7cc1, 0xbb74d671d232f800}, {0x7c83, 0xa99b269d922e6800}, {0x7c82, 0xb0983b718662c000}, 0x0100},
    {true, {0x7cc1, 0xbb74d671d232f800}, {0x7c83, 0xa99b269d922e6800}, {0xfc82, 0xa29e11c99dfa1000}, 0x0300},
    {false, {0xf365, 0xe3266e3316400000}, {0x7314, 0xfd8c020000000000}, {0xf334, 0xc609d40000000000}, 0x0400},
    {true, {0xf365, 0xe3266e3316400000}, {0x7314, 0xfd8c020000000000}, {0xf334, 0xc609d40000000000}, 0x0400},
    {false, {0x8681, 0x94218037fee52fb9}, {0x867f, 0x94218037fee52fb9}, {0x8000, 0x0000000000000000}, 0x0100},
    {true, {0x8681, 0x94218037fee52fb9}, {0x867f, 0x94218037fee52fb9}, {0x8000, 0x0000000000000000}, 0x0100},
    {false, {0xdf74, 0xf1a7db077ee95c4f}, {0x5f75, 0xf1a7db077ee95c51}, {0xdf74, 0xf1a7db077ee95c4f}, 0x0000},
    {true, {0xdf74, 0xf1a7db077ee95c4f}, {0x5f75, 0xf1a7db077ee95c51}, {0xdf74, 0xf1a7db077ee95c4f}, 0x0000},
    {false, {0xa314, 0x887238c3277a5560}, {0xa2f2, 0x9ad7c59317489412}, {0xa2f0, 0xa76c993601fe8420}, 0x0100},
    {true, {0xa314, 0x887238c3277a5560}, {0xa2f2, 0x9ad7c59317489412}, {0xa2f0, 0xa76c993601fe8420}, 0x0100},
    {false, {0x73f4, 0xa0c7b193e1bbc800}, {0x73a8, 0xc7177620beb6f800}, {0x73c8, 0xb4bd0b3de4e9e800}, 0x0400},
    {true, {0x73f4, 0xa0c7b193e1bbc800}, {0x73a8, 0xc7177620beb6f800}, {0x73c8, 0xb4bd0b3de4e9e800}, 0x0400},
    {false, {0x0022, 0xe0df4066102e1001}, {0x8001, 0xa7f02c958495a34e}, {0x0000, 0x6e10baf5a38ed0d4}, 0x4000},
    {true, {0x0022, 0xe0df4066102e1001}, {0x8001, 0xa7f02c958495a34e}, {0x8000, 0x39df719fe106d27a}, 0x4200},
    {false, {0x000f, 0xde5e6fb3abab7509}, {0x8001, 0xe9c6e901579a9796}, {0x0000, 0x6f44b935fa7674c0}, 0x0000},
    {true, {0x000f, 0xde5e6fb3abab7509}, {0x8001, 0xe9c6e901579a9796}, {0x0000, 0x6f44b935fa7674c0}, 0x0000},
    {false, {0xcbe1, 0xe58ebd63afbe3b7f}, {0x12fa, 0x8eca263cfe013e7d}, {0xcbb8, 0x97fc643b54cd44c0}, 0x0400},
    {true, {0xcbe1, 0xe58ebd63afbe3b7f}, {0x12fa, 0x8eca263cfe013e7d}, {0xcbb8, 0x97fc643b54cd44c0}, 0x0400},
    {false, {0x93b7, 0xdf7604ce436e1ca9}, {0x93b8, 0xdf7604ce436e1ca7}, {0x93b7, 0xdf7604ce436e1ca9}, 0x0000},
    {true, {0x93b7, 0xdf7604ce436e1ca9}, {0x93b8, 0xdf7604ce436e1ca7}, {0x13b7, 0xdf7604ce436e1ca5}, 0x0200},
    {false, {0x793a, 0x807df47606b93de0}, {0xf939, 0x807df47606b93dde}, {0x78fc, 0x8000000000000000}, 0x4000},
    {true, {0x793a, 0x807df47606b93de0}, {0xf939, 0x807df47606b93dde}, {0x78fc, 0x8000000000000000}, 0x4000},
    {false, {0x52bf, 0xde77095394000000}, {0x52c2, 0x8000000000000000}, {0x52bf, 0xde77095394000000}, 0x0000},
    {true, {0x52bf, 0xde77095394000000}, {0x52c2, 0x8000000000000000}, {0x52bf, 0xde77095394000000}, 0x0000},
    {false, {0x2186, 0xa482940a25e391bd}, {0xa137, 0x9bff77c6de2f884e}, {0x2155, 0x8f05a3e782de41b0}, 0x0400},
    {true, {0x2186, 0xa482940a25e391bd}, {0xa137, 0x9bff77c6de2f884e}, {0x2155, 0x8f05a3e782de41b0}, 0x0400},
    {false, {0x228a, 0x812ff57e78fd4b0b}, {0x223c, 0x91e638214d4b2735}, {0x225b, 0xc3e98a4f46720f10}, 0x0400},
    {true, {0x228a, 0x812ff57e78fd4b0b}, {0x223c, 0x91e638214d4b2735}, {0x225b, 0xc3e98a4f46720f10}, 0x0400},
    {false, {0x0038, 0xe293c30f2f6f3562}, {0x0002, 0xb922abc9baafc540}, {0x0002, 0xa6e9b7c0176588c0}, 0x0200},
    {true, {0x0038, 0xe293c30f2f6f3562}, {0x0002, 0xb922abc9baafc540}, {0x8000, 0x2471e81346947900}, 0x4000},
    {false, {0x0009, 0xb7b6d047ffcc0a77}, {0x0002, 0xff5cfc7abc1f41a1}, {0x0000, 0x2bfacfc895934b48}, 0x0100},
    {true, {0x0009, 0xb7b6d047ffcc0a77}, {0x0002, 0xff5cfc7abc1f41a1}, {0x0000, 0x2bfacfc895934b48}, 0x0100},
    {false, {0x8016, 0xf80c711920d9d0c2}, {0x0000, 0x000000000ea00dca}, {0x8000, 0x00000000079409b4}, 0x4102},
    {true, {0x8016, 0xf80c711920d9d0c2}, {0x0000, 0x000000000ea00dca}, {0x0000, 0x00000000070c0416}, 0x4302},
    {false, {0x1233, 0xa9b408b31d6426be}, {0x9234, 0xa9b408b31d6426be}, {0x1233, 0xa9b408b31d6426be}, 0x0000},
    {true, {0x1233, 0xa9b408b31d6426be}, {0x9234, 0xa9b408b31d6426be}, {0x1233, 0xa9b408b31d6426be}, 0x0000},
    {false, {0x47e0, 0x9ce1a09629ffc3c2}, {0xc7ba, 0xcbba237be83db995}, {0x47b7, 0xf29ba36736132640}, 0x0000},
    {true, {0x47e0, 0x9ce1a09629ffc3c2}, {0xc7ba, 0xcbba237be83db995}, {0x47b7, 0xf29ba36736132640}, 0x0000},
    {false, {0x233d, 0xefb5a1515005d000}, {0xa33b, 0xe1ae1c2b21f9e000}, {0x2339, 0xe0785262e0bf0000}, 0x0100},
    {true, {0x233d, 0xefb5a1515005d000}, {0xa33b, 0xe1ae1c2b21f9e000}, {0x2339, 0xe0785262e0bf0000}, 0x0100},
    {false, {0x3a6a, 0xb078365eec2ed800}, {0x3a42, 0xf32b91014a1d3000}, {0x3a41, 0xa79263aa2fa02000}, 0x0300},
    {true, {0x3a6a, 0xb078365eec2ed800}, {0x3a42, 0xf32b91014a1d3000}, {0x3a41, 0xa79263aa2fa02000}, 0x0300},
    {false, {0x850e, 0xa7e645587a12d000}, {0x84be, 0xd7ad5439498a1800}, {0x84db, 0x92ce5308f34ec000}, 0x0400},
    {true, {0x850e, 0xa7e645587a12d000}, {0x84be, 0xd7ad5439498a1800}, {0x84db, 0x92ce5308f34ec000}, 0x0400},
    {false, {0x1e32, 0xaa8cb6be75f69000}, {0x1e03, 0xa87a28386bbb0000}, {0x1e02, 0xd9902f74628e0000}, 0x4200},
    {true, {0x1e32, 0xaa8cb6be75f69000}, {0x1e03, 0xa87a28386bbb0000}, {0x9e01, 0xeec841f8e9d00000}, 0x0100},
    {false, {0x773d, 0x9a60b904166265f2}, {0x773e, 0x9a60b904166265f2}, {0x773d, 0x9a60b904166265f2}, 0x0000},
    {true, {0x773d, 0x9a60b904166265f2}, {0x773e, 0x9a60b904166265f2}, {0x773d, 0x9a60b904166265f2}, 0x0000},
    {false, {0x71c1, 0xdc00454ec0000000}, {0xf176, 0xba00000000000000}, {0x7196, 0x8600000000000000}, 0x0400},
    {true, {0x71c1, 0xdc00454ec0000000}, {0xf176, 0xba00000000000000}, {0x7196, 0x8600000000000000}, 0x0400},
    {false, {0xb616, 0xd1fc8f7739a1e471}, {0xb5ea, 0xb9d097822e1d7311}, {0xb5e9, 0xf9caa7715a6725fa}, 0x4200},
    {true, {0xb616, 0xd1fc8f7739a1e471}, {0xb5ea, 0xb9d097822e1d7311}, {0x35e8, 0xf3ad0f2603a78050}, 0x0100},
    {false, {0x0015, 0x93d98070a4825041}, {0x8002, 0xec489150547a816d}, {0x0002, 0x98aaa7cfec19df5a}, 0x4100},
    {true, {0x0015, 0x93d98070a4825041}, {0x8002, 0xec489150547a816d}, {0x8001, 0xa73bd300d0c14426}, 0x4300},
    {false, {0xfa46, 0xf1436890fab849ce}, {0x79d0, 0x92be973900000000}, {0xfa0f, 0x8b74550e00000000}, 0x0400},
    {true, {0xfa46, 0xf1436890fab849ce}, {0x79d0, 0x92be973900000000}, {0xfa0f, 0x8b74550e00000000}, 0x0400},
    {false, {0x8111, 0x97950c12cd242fc8}, {0x00cd, 0xbf627db83b2590a9}, {0x80eb, 0xa4d284484ea4dfd4}, 0x0400},
    {true, {0x8111, 0x97950c12cd242fc8}, {0x00cd, 0xbf627db83b2590a9}, {0x80eb, 0xa4d284484ea4dfd4}, 0x0400},
    {false, {0x0a5b, 0xf046eba416ae4f9c}, {0x8a5a, 0xf046eba416ae4f9d}, {0x0a5a, 0xf046eba416ae4f9b}, 0x0200},
    {true, {0x0a5b, 0xf046eba416ae4f9c}, {0x8a5a, 0xf046eba416ae4f9d}, {0x8a1c, 0x8000000000000000}, 0x4000},
    {false, {0xb2fd, 0xe703675b6a4206dd}, {0xb2fc, 0xd1fa9acf83cf9b03}, {0xb2fa, 0xa846645f33935ed0}, 0x4000},
    {true, {0xb2fd, 0xe703675b6a4206dd}, {0xb2fc, 0xd1fa9acf83cf9b03}, {0xb2fa, 0xa846645f33935ed0}, 0x4000},
    {false, {0xd744, 0xc159aaa8e6931000}, {0xd6da, 0xd89bd796bc837000}, {0xd719, 0x9f4744d7f8050000}, 0x0400},
    {true, {0xd744, 0xc159aaa8e6931000}, {0xd6da, 0xd89bd796bc837000}, {0xd719, 0x9f4744d7f8050000}, 0x0400},
    {false, {0x000a, 0xbb1b932ae275791a}, {0x0002, 0xeead6e85c96067a3}, {0x0002, 0xa414d25d222822a8}, 0x0000},
    {true, {0x000a, 0xbb1b932ae275791a}, {0x0002, 0xeead6e85c96067a3}, {0x8001, 0x953138514e7089f6}, 0x0200},
    {false, {0x62f5, 0xef816bed30cd2800}, {0xe2d9, 0xcc49449544598000}, {0x62d4, 0x8ac4e67cc5200000}, 0x4000},
    {true, {0x62f5, 0xef816bed30cd2800}, {0xe2d9, 0xcc49449544598000}, {0x62d4, 0x8ac4e67cc5200000}, 0x4000},
    {false, {0xe304, 0xfdea68fbe92ac1b9}, {0x7a1e, 0xba1f5bee5bb24c53}, {0xe304, 0xfdea68fbe92ac1b9}, 0x0000},
    {true, {0xe304, 0xfdea68fbe92ac1b9}, {0x7a1e, 0xba1f5bee5bb24c53}, {0xe304, 0xfdea68fbe92ac1b9}, 0x0000},
    {false, {0x078d, 0xc59543b32b529168}, {0x8789, 0xe6e289b0fbe8de96}, {0x0789, 0x9fd33d35ea55c8e2}, 0x0300},
    {true, {0x078d, 0xc59543b32b529168}, {0x8789, 0xe6e289b0fbe8de96}, {0x8788, 0x8e1e98f623262b68}, 0x4100},
    {false, {0xac19, 0x808061ddf1316800}, {0xabf5, 0xad30d5927e165800}, {0xabf4, 0x9025b5142e881000}, 0x0300},
    {true, {0xac19, 0x808061ddf1316800}, {0xabf5, 0xad30d5927e165800}, {0xabf4, 0x9025b5142e881000}, 0x0300},
    {false, {0x7e23, 0xb9aa26502b35288e}, {0xfdc3, 0xf20ded1ecf34e3fb}, {0x7e03, 0xb5c33cffea2b079b}, 0x0400},
    {true, {0x7e23, 0xb9aa26502b35288e}, {0xfdc3, 0xf20ded1ecf34e3fb}, {0x7e03, 0xb5c33cffea2b079b}, 0x0400},
    {false, {0xdd00, 0xb2e0e942f9e58b92}, {0xad0a, 0x99761b9c7e00f241}, {0xdcca, 0x96f804011bb866fb}, 0x0400},
    {true, {0xdd00, 0xb2e0e942f9e58b92}, {0xad0a, 0x99761b9c7e00f241}, {0xdcca, 0x96f804011bb866fb}, 0x0400},
    {false, {0x7e44, 0xaa8f398f74f11e68}, {0x37ec, 0xbc7602ab6845e804}, {0x7e0a, 0xa60224478ded2a60}, 0x0400},
    {true, {0x7e44, 0xaa8f398f74f11e68}, {0x37ec, 0xbc7602ab6845e804}, {0x7e0a, 0xa60224478ded2a60}, 0x0400},
    {false, {0x1823, 0xb955c242cf9b5800}, {0x1824, 0xe3840cb6c0547800}, {0x1823, 0xb955c242cf9b5800}, 0x0000},
    {true, {0x1823, 0xb955c242cf9b5800}, {0x1824, 0xe3840cb6c0547800}, {0x1823, 0xb955c242cf9b5800}, 0x0000},
    {false, {0x7ee1, 0xc000000000000000}, {0x7e78, 0xa6a3f10bf8fa9800}, {0x7eb7, 0xc6eaba9a978f4000}, 0x0400},
    {true, {0x7ee1, 0xc000000000000000}, {0x7e78, 0xa6a3f10bf8fa9800}, {0x7eb7, 0xc6eaba9a978f4000}, 0x0400},
    {false, {0x6fb1, 0xcf1fdcd2092fe1d9}, {0xec74, 0xefe1e6b2a86ce6a4}, {0x6f72, 0x86d721d1d09df1d0}, 0x0400},
    {true, {0x6fb1, 0xcf1fdcd2092fe1d9}, {0xec74, 0xefe1e6b2a86ce6a4}, {0x6f72, 0x86d721d1d09df1d0}, 0x0400},
    {false, {0x4ae0, 0xdd4d7d0cfd06eb3a}, {0x4adf, 0xdd4d7d0cfd06eb3c}, {0x4adf, 0xdd4d7d0cfd06eb38}, 0x0200},
    {true, {0x4ae0, 0xdd4d7d0cfd06eb3a}, {0x4adf, 0xdd4d7d0cfd06eb3c}, {0xcaa2, 0x8000000000000000}, 0x4000},
    {false, {0x8c6a, 0xaae735043c79a000}, {0x0c44, 0xafd9b501d0dc6800}, {0x8c44, 0x95fad9a0d3dbe800}, 0x4300},
    {true, {0x8c6a, 0xaae735043c79a000}, {0x0c44, 0xafd9b501d0dc6800}, {0x0c41, 0xcef6db07e8040000}, 0x0000},
    {false, {0x94f1, 0x8a90ca64098a3cac}, {0x14ef, 0x8a90ca64098a3caa}, {0x94b3, 0x8000000000000000}, 0x0100},
    {true, {0x94f1, 0x8a90ca64098a3cac}, {0x14ef, 0x8a90ca64098a3caa}, {0x94b3, 0x8000000000000000}, 0x0100},
    {false, {0x7023, 0xe970168d8c20d76a}, {0xeffc, 0x9148e1c1e4992b41}, {0x6ffa, 0xc33efaac0fd485a4}, 0x4300},
    {true, {0x7023, 0xe970168d8c20d76a}, {0xeffc, 0x9148e1c1e4992b41}, {0x6ffa, 0xc33efaac0fd485a4}, 0x4300},
};

}  // namespace

CB_TEST("core.x87_remainder.as_the_processor_gives_them", [] {
    for (const Recorded& r : kRecorded) {
        const x87::Remainder ours = (r.nearest ? x87::nearest_remainder : x87::truncated_remainder)(r.x.bytes(), r.y.bytes());
        CB_CHECK(ours.value == r.value.bytes());
        CB_CHECK_EQ(ours.status, r.status);
    }
});

// The same instructions in code that a machine runs, Unicorn or our own. Unicorn's own answers were wrong for most of these pairs: this fails where its helper functions are not found.
CB_TEST("core.x87_remainder.a_machine_gives_the_same", [] {
    const auto& uc = emu::unicorn::api();
    if (!uc.uc_arch_supported(UC_ARCH_X86)) return;
    CB_CHECK_EQ(emu::unicorn::remainders_not_corrected(), "");   // (another build of Unicorn: its bytes belong in unicorn_api.cpp)
    constexpr std::uint32_t kCode = 0x1000, kData = 0x2000;
    for (const uc_mode mode : {UC_MODE_16, UC_MODE_32, UC_MODE_64}) {
        if (mode == UC_MODE_64 && emu::unicorn::is_own()) continue;   // (the own 64-bit machine leaves the x87 to the description, which rounds)
        const emu::unicorn::Handle engine(UC_ARCH_X86, mode);
        emu::unicorn::check(uc.uc_mem_map(engine.get(), 0, 0x4000, UC_PROT_ALL), "uc_mem_map");
        for (const Recorded& r : kRecorded) {
            const x87::Extended x = r.x.bytes(), y = r.y.bytes();
            std::uint8_t in[32] = {}, out[32] = {};
            std::memcpy(in, y.data(), 10);
            std::memcpy(in + 16, x.data(), 10);
            // fninit / fld y / fld x / the remainder / fnstsw / fstp / fstp: the second shows that the stack is as deep as before
            const std::uint8_t second = r.nearest ? 0xF5 : 0xF8;
            std::string code = "\xDB\xE3";
            const auto memory = [&](std::uint8_t op, std::uint8_t field, std::uint32_t at) {
                code += static_cast<char>(op);
                code += static_cast<char>((field << 3) | (mode == UC_MODE_16 ? 6 : mode == UC_MODE_32 ? 5 : 4));
                if (mode == UC_MODE_64) code += '\x25';   // (an address without a register needs this byte there)
                code.append(reinterpret_cast<const char*>(&at), mode == UC_MODE_16 ? 2 : 4);
            };
            memory(0xDB, 5, kData);
            memory(0xDB, 5, kData + 16);
            code += '\xD9';
            code += static_cast<char>(second);
            memory(0xDD, 7, kData + 28);
            memory(0xDB, 7, kData);
            memory(0xDB, 7, kData + 16);
            uc.uc_mem_write(engine.get(), kCode, code.data(), code.size());
            uc.uc_ctl(engine.get(), UC_CTL_WRITE(UC_CTL_TB_REMOVE_CACHE, 2), std::uint64_t{kCode}, std::uint64_t{kCode} + code.size());
            uc.uc_mem_write(engine.get(), kData, in, sizeof in);
            emu::unicorn::check(uc.uc_emu_start(engine.get(), kCode, kCode + code.size(), 0, 0), "uc_emu_start");
            uc.uc_mem_read(engine.get(), kData, out, sizeof out);
            std::uint16_t status = 0;
            std::memcpy(&status, out + 28, 2);
            CB_CHECK(std::memcmp(out, r.value.bytes().data(), 10) == 0);
            CB_CHECK(std::memcmp(out + 16, y.data(), 10) == 0);
            CB_CHECK_EQ(status & x87::kConditionBits, r.status & x87::kConditionBits);
        }
    }
});
