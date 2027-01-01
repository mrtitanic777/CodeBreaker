// The decompiler's sparse sets: a copy shares the original's blocks, and a change to one of the two is not seen in the other.
#include "java/decompiler/fast_sets.hpp"

#include <string>
#include <vector>

#include "core/testing.hpp"

namespace dec = cb::java::decompiler;

CB_TEST("java.decompiler.fast_sets.a_copy_is_changed_alone", [] {
    dec::DecompilerScope scope{dec::DecompilerContext{}};
    dec::FastSparseSetFactory<int> factory({});
    dec::FastSparseSet<int>* first = factory.spawn_empty_set();
    for (int i = 0; i < 100; i += 3) first->add(i);
    dec::FastSparseSet<int>* second = first->get_copy();
    dec::FastSparseSet<int>* third = second->get_copy();
    CB_CHECK(second->equals(first) && third->equals(first));
    second->add(500);
    first->remove(0);
    CB_CHECK(!first->contains(500) && !first->contains(0) && first->contains(99));
    CB_CHECK(second->contains(500) && second->contains(0));
    CB_CHECK(!third->contains(500) && third->contains(0));
    // walked while its copy is changed, and changed by the walk
    std::vector<int> seen;
    for (auto it = third->iterator(); it.has_next();) {
        seen.push_back(it.next());
        if (seen.size() == 2) it.remove();
        second->remove(seen.back());
    }
    CB_CHECK_EQ(seen.size(), std::size_t{34});
    CB_CHECK(!third->contains(seen[1]) && first->contains(seen[1]) && !second->contains(seen[1]));
});

CB_TEST("java.decompiler.fast_sets.two_sets_put_together", [] {
    dec::DecompilerScope scope{dec::DecompilerContext{}};
    dec::FastSparseSetFactory<int> factory({});
    dec::FastSparseSet<int>*a = factory.spawn_empty_set(), *b = factory.spawn_empty_set();
    for (int i = 0; i < 200; i += 2) a->add(i);
    for (int i = 0; i < 400; i += 5) b->add(i);
    const auto check = [&](const char* what, const dec::FastSparseSet<int>* set, auto&& in) {
        dec::FastSparseSet<int>* own = set->get_copy();
        for (int i = 0; i < 400; ++i)
            if (own->contains(i) != in(i)) {
                CB_CHECK_EQ(std::string(what), std::to_string(i));
                return;
            }
        CB_CHECK_EQ(own->is_empty(), false);
    };
    const auto of_a = [](int i) { return i < 200 && i % 2 == 0; };
    const auto of_b = [](int i) { return i % 5 == 0; };
    dec::FastSparseSet<int>* c = a->get_copy();
    c->union_(b);
    check("union", c, [&](int i) { return of_a(i) || of_b(i); });
    c = a->get_copy();
    c->intersection(b);
    check("intersection", c, [&](int i) { return of_a(i) && of_b(i); });
    c = a->get_copy();
    c->symdiff(b);
    check("symdiff", c, [&](int i) { return of_a(i) != of_b(i); });
    c = a->get_copy();
    c->complement(b);
    check("complement", c, [&](int i) { return of_a(i) && !of_b(i); });
    check("the first, as it was", a, of_a);
    check("the second, as it was", b, of_b);
    c = a->get_copy();
    c->symdiff(a);
    CB_CHECK(c->is_empty());
    check("the first still", a, of_a);
});
