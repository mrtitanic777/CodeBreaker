// decompile/engine/session.hh -- a program opened for decompiling, and the analyses that decompile its functions.
//
// decompiler.exe reads a description, decompiles what it lists and ends. The kernel keeps the program open instead: a Program is the
// description read once, never changed after; an Analyst is one analysis of it, ready for any function. Setting an Analyst up is
// most of the cost of decompiling one small function, so a caller keeps it. Any thread may use an Analyst, one at a time.
#pragma once

#include <cstddef>
#include <cstdint>
#include <iosfwd>
#include <memory>
#include <set>
#include <string>

namespace decompiler_session {

struct Options {
  bool structs = false;                // recover structures from field accesses
  bool l2 = false;                     // write each function's L2 document
  bool frame16 = false;                // ... which says where the original keeps each local
  unsigned max_instructions = 20000;   // a longer function is given up
};

class Program {
 public:
  virtual ~Program() = default;
  virtual std::size_t count() const = 0;                       // the functions to write, in the description's order
  virtual std::uint64_t address(std::size_t i) const = 0;
  virtual const std::string& name(std::size_t i) const = 0;
};

// Where the processors' descriptions are; once per process, before the first Analyst. False, with the reason, when they cannot be read.
bool start(const std::string& languages, std::string& error);

// Reads a description (its lines: decompiler.cc). `only`: just the functions at these addresses; empty: all of them. Null, with the reason.
std::shared_ptr<const Program> read(std::istream& in, const std::string& name, const std::set<std::uint64_t>& only, const Options& options,
                                    std::string& error);

class Analyst {
 public:
  explicit Analyst(std::shared_ptr<const Program> program);    // throws std::runtime_error
  ~Analyst();
  Analyst(const Analyst&) = delete;
  Analyst& operator=(const Analyst&) = delete;

  // The i-th function onto `out`: its marker, what it touches, its C (or why it has none).
  void decompile(std::size_t i, std::ostream& out);
  std::string messages() const;                                // what setting up had to say

 private:
  struct Parts;
  std::unique_ptr<Parts> parts_;
};

}  // namespace decompiler_session
