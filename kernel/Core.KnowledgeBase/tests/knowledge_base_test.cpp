// The knowledge base inside the kernel: what its callers cannot see. Its behaviour is tested through them (Core.Knowledge's store_test.cpp).
#include "knowledge_base/knowledge_base.hpp"

#include <atomic>
#include <thread>

#include "core/fs.hpp"
#include "core/testing.hpp"

namespace {

CB_TEST("knowledge_base.many_open_a_new_one_at_once", [] {
    // SQLite refuses all but one of those that make a new file ready together; the others wait and go on.
    cb::fs::ScopedTempDir dir("cb-knowledge-base-new");
    std::atomic<int> refused = 0;
    for (int round = 0; round < 20; ++round) {
        std::atomic<bool> go = false;
        std::vector<std::thread> openers;
        for (int t = 0; t < 6; ++t)
            openers.emplace_back([&, round] {
                while (!go) std::this_thread::yield();
                try {
                    cb::knowledge_base::KnowledgeBase base(dir.path() / ("k" + std::to_string(round) + ".sqlite"));
                } catch (const std::exception&) {
                    ++refused;
                }
            });
        go = true;
        for (std::thread& opener : openers) opener.join();
    }
    CB_CHECK_EQ(refused.load(), 0);
});

CB_TEST("knowledge_base.the_digest_of_one_piece_is_the_one_in_the_file", [] {
    // Asked for by its key, before and after its kind was, and after another connection wrote it.
    cb::fs::ScopedTempDir dir("cb-knowledge-base-digest");
    cb::knowledge_base::KnowledgeBase base(dir.path() / "k.sqlite"), other(dir.path() / "k.sqlite");
    const cb::Bytes value{1, 2, 3};
    const auto make = [&](cb::knowledge_base::KnowledgeBase& in, const std::string& stamp, std::string_view digest) {
        const std::vector<cb::knowledge_base::Change> changes{{.key = "a", .value = value, .digest = digest, .source = "test", .origin = "derived"},
                                                              {.key = "b", .value = value, .digest = "same", .source = "test", .origin = "derived"}};
        in.replace_kind("p", "k", stamp, "test", changes);
    };
    CB_CHECK(!base.digest("p", "k", "a").has_value());
    make(base, "1", "first");
    CB_CHECK(base.digest("p", "k", "a") == std::optional<std::string>("first"));
    CB_CHECK(base.digest("p", "k", "b") == std::optional<std::string>("same"));
    CB_CHECK(!base.digest("p", "k", "c").has_value());
    CB_CHECK(!base.digest("p", "other", "a").has_value());
    const std::optional<std::string> whole = base.digest("p", "k", std::nullopt);
    make(other, "2", "second");
    CB_CHECK(base.digest("p", "k", "a") == std::optional<std::string>("second"));
    CB_CHECK(base.digest("p", "k", std::nullopt) != whole);
});

CB_TEST("knowledge_base.readers_see_whole_writes_only", [] {
    // A kind is made again and again while others read it: a reader finds one make's pieces, never a mix or half.
    cb::fs::ScopedTempDir dir("cb-knowledge-base");
    cb::knowledge_base::KnowledgeBase base(dir.path() / "k.sqlite");
    const auto make = [&](const std::string& stamp) {
        std::vector<std::string> keys;
        for (int i = 0; i < 20; ++i) keys.push_back(std::to_string(i));
        const cb::Bytes value(stamp.begin(), stamp.end());
        std::vector<cb::knowledge_base::Change> changes;
        for (const std::string& key : keys) changes.push_back({.key = key, .value = value, .digest = stamp, .source = "test", .origin = "derived"});
        base.replace_kind("p", "k", stamp, "test", changes);
    };
    make("0");
    std::atomic<bool> stop = false;
    std::atomic<int> wrong = 0, reads = 0;
    std::vector<std::thread> readers;
    for (int t = 0; t < 4; ++t)
        readers.emplace_back([&] {
            do {   // (once at least: on a busy computer the writes may be over before a reader starts)
                const auto pieces = base.pieces("p", "k", "");
                bool same = pieces.size() == 20;
                for (const auto& piece : pieces) same = same && piece.digest == pieces.front().digest;
                wrong += same ? 0 : 1;
                ++reads;
            } while (!stop);
        });
    for (int i = 1; i <= 50; ++i) make(std::to_string(i));
    stop = true;
    for (std::thread& reader : readers) reader.join();
    CB_CHECK_EQ(wrong.load(), 0);
    CB_CHECK(reads.load() > 0);
});

}  // namespace
