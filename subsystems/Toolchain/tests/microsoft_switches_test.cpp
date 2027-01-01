#include "toolchain/microsoft_switches.hpp"

#include "core/testing.hpp"

using cb::toolchain::has_own_stack_segment;
using cb::toolchain::loads_data_segment;

CB_TEST("toolchain.microsoft_switches.what_a_memory_model_says_of_the_segments", [] {
    for (const char* const one : {"/AMw", "/G2s /AMw /Ox", "-ASw", "/Alfw", "/AMu", "/Alfu"}) CB_CHECK(has_own_stack_segment(one));
    for (const char* const one : {"", "/AM", "/AS /Gw", "/Alfd", "/Ow"}) CB_CHECK(!has_own_stack_segment(one));
    for (const char* const one : {"/AMu", "/Alfu"}) CB_CHECK(loads_data_segment(one));
    for (const char* const one : {"/AM", "/AMw", "/Alfw", "/u"}) CB_CHECK(!loads_data_segment(one));
});
