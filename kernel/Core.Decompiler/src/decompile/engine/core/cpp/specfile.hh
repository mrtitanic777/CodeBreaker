// specfile.hh -- (CodeBreaker's) a processor's description opened for reading: the file, or, in a download,
// its bytes in Core.dll (core/data_file.hpp).
#ifndef __SPECFILE_HH__
#define __SPECFILE_HH__

#include <fstream>
#include <istream>
#include <optional>
#include <string>
#include <string_view>

#include "core/data_file.hpp"

namespace ghidra {

/// \brief An input stream on a specification file, wherever it is; false when there is none
class SpecFile : public std::istream {
  /// \brief Bytes that are in memory, read where they are
  class View : public std::streambuf {
  public:
    void open(std::string_view s) { char *p = const_cast<char *>(s.data()); setg(p,p,p + s.size()); }
  protected:
    pos_type seekoff(off_type off,std::ios_base::seekdir dir,std::ios_base::openmode) override {
      const off_type at = off + (dir == std::ios_base::beg ? off_type(0) : dir == std::ios_base::cur ? off_type(gptr() - eback()) : off_type(egptr() - eback()));
      if (at < 0 || at > egptr() - eback()) return pos_type(off_type(-1));
      setg(eback(),eback() + at,egptr());
      return pos_type(at);
    }
    pos_type seekpos(pos_type pos,std::ios_base::openmode mode) override { return seekoff(off_type(pos),std::ios_base::beg,mode); }
  };
  std::filebuf file;
  View view;
public:
  explicit SpecFile(const std::string &path,std::ios_base::openmode mode = std::ios_base::in) : std::istream(nullptr) {
    if (file.open(path.c_str(),mode | std::ios_base::in) != nullptr) {
      rdbuf(&file);			// (and the stream is good)
      return;
    }
    if (const std::optional<std::string_view> packed = cb::data_file::find(std::filesystem::path(path))) {
      view.open(*packed);
      rdbuf(&view);
      if ((mode & std::ios_base::ate) != 0) seekg(0,std::ios_base::end);
      return;
    }
    setstate(std::ios_base::failbit);
  }
  static bool there(const std::string &path) { return SpecFile(path).good(); }
};

} // End namespace ghidra
#endif
