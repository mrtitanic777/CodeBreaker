// x86link_replay <corpus> <scratch> <watcom rel folder> [jobs] -- every captured wlink run linked again in-process (x86link_replay.hpp); prints each
// case that differs (or cannot be replayed) and the count; exit 0 when every case that can be replayed is the same.
#include <cstdio>
#include <cstdlib>

#include "build/replay/x86link_replay.hpp"
#include "core/fs.hpp"

int main(int argc, char** argv) {
    if (argc != 4 && argc != 5) {
        std::fprintf(stderr, "usage: x86link_replay <corpus> <scratch> <watcom rel folder> [jobs]\n");
        return 2;
    }
    const auto outcomes = cb::build::x86link::replay::all(cb::fs::from_text(argv[1]), cb::fs::from_text(argv[2]), cb::fs::from_text(argv[3]),
        argc == 5 ? static_cast<unsigned>(std::strtoul(argv[4], nullptr, 10)) : 1);
    std::size_t same = 0, skipped = 0;
    for (const auto& o : outcomes) {
        if (o.same) {
            ++same;
            continue;
        }
        if (o.skipped) ++skipped;
        std::printf("  %s: %s\n", o.id.c_str(), o.why.c_str());
    }
    std::printf("%zu of %zu links the same (%zu not replayable)\n", same, outcomes.size() - skipped, skipped);
    return same + skipped == outcomes.size() && same > 0 ? 0 : 1;
}
