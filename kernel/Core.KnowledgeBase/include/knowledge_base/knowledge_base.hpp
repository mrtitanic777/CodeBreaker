// knowledge_base/knowledge_base.hpp -- the knowledge base inside the kernel: one SQLite file of pieces of knowledge and of the names of bodies.
//
// A piece is (platform, kind, key) with a value. The kernel keeps a value as the bytes its caller made (knowledge/value.hpp's encoding) and
// the digest the caller gives; it never looks inside. What a piece is, where it came from and which files it is read from is
// knowledge/store.hpp's to say.
//
// Any thread may call. Writes and digests take turns on one connection; a read that finds it taken uses a connection of its own, so
// readers do not wait for each other.
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "core/bytes.hpp"

namespace cb::knowledge_base {

struct Piece {
    std::string platform;
    std::string kind;
    std::string key;
    std::optional<Bytes> value;   // none: a damaged row
    std::string digest;
    std::string source;
    std::string origin;           // "authored", "derived", "learned" or "given"
    double made = 0;              // seconds since the epoch
};

// A piece to keep, or with `remove`, to take away.
struct Change {
    std::string_view platform, kind, key;
    ByteView value;
    std::string_view digest, source, origin;
    bool remove = false;
};

// The pieces of a kind that came one way.
struct KindCount {
    std::string platform, kind, origin;
    std::string source;           // what the whole kind was made from
    std::int64_t keys = 0;
    std::int64_t bytes = 0;
};

// A function's body: where it is in its module, its digest, and a name.
struct Body {
    std::string address;
    std::string digest;
    std::optional<std::string> name;
    std::optional<std::string> source;
};

struct BodyCounts {
    std::int64_t recorded = 0, distinct = 0, in_several_modules = 0, copies = 0;
};

class KnowledgeBase {
public:
    // Opens the file, creating it and its folder.
    explicit KnowledgeBase(const std::filesystem::path& file);
    ~KnowledgeBase();
    KnowledgeBase(const KnowledgeBase&) = delete;
    KnowledgeBase& operator=(const KnowledgeBase&) = delete;

    std::optional<Piece> read(std::string_view platform, std::string_view kind, std::string_view key);
    // The pieces of a kind: those of a whole make in the order they were made, then the others in the order they came. An empty
    // `kind` and `platform`: every piece, in the order they came. An `origin` that is not empty: only those.
    std::vector<Piece> pieces(std::string_view platform, std::string_view kind, std::string_view origin);
    // All or none.
    void write(std::span<const Change> changes);
    // A whole kind made again under `stamp`: its authored and derived pieces are replaced, learned and given ones stay.
    void replace_kind(std::string_view platform, std::string_view kind, std::string_view stamp, std::string_view source,
                      std::span<const Change> pieces);
    std::optional<std::string> stamp(std::string_view platform, std::string_view kind);
    void set_stamp(std::string_view platform, std::string_view kind, std::string_view stamp, std::string_view source);
    // A piece's digest, or with no key one over every piece's of the kind; none when there is nothing.
    std::optional<std::string> digest(std::string_view platform, std::string_view kind, std::optional<std::string_view> key);
    std::vector<KindCount> kinds(std::string_view platform);

    std::optional<std::string> mark(std::string_view what);
    void set_mark(std::string_view what, std::string_view mark);

    void add_module(std::string_view module, std::string_view name, std::string_view platform);
    void set_bodies(std::string_view module, std::span<const Body> bodies);
    std::vector<Body> bodies(std::string_view module);
    void name_bodies(std::span<const Body> names);
    // The name given to a body, else the one every module that names it agrees on.
    std::optional<Body> body_name(std::string_view digest);
    // The names a module's bodies have by hand or from other modules, by address.
    std::vector<Body> names_of_module(std::string_view module);
    // Every name given by hand, in the order given.
    std::vector<Body> given_names();
    std::int64_t modules_with_body(std::string_view digest);
    BodyCounts body_counts();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace cb::knowledge_base
