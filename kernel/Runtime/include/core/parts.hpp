// core/parts.hpp -- the parts of CodeBreaker that are inside the running program.
//
// CodeBreaker is built in two forms from the same source. In one, its parts are files side by side: Core.dll, the format drivers, Judge.exe and
// so on. In the other they are all linked into one CodeBreaker.exe, which exports their functions as they would, and is started again as the
// programs among them. Whoever loads or starts a part names it by its place beside the program, in both forms; core/dynlib.hpp and
// core/process.hpp ask here when there is no such file.
#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace cb::parts {

// The file names of the parts in the running program ("Core.dll", "Judge.exe"), as its CbProgram_GetPartName says them; none in the other form.
const std::vector<std::string>& names();
bool has(std::string_view file_name);

// Whether `file` can be loaded or started: it is on the disk, or it is a part of the running program, named by its place beside it.
bool is_inside(const std::filesystem::path& file);
bool is_there(const std::filesystem::path& file);

// Where the one program keeps what is not in it: settings.json, the keys, what it works with. Empty for the other form, which has its folder.
//   beside the program, when its settings.json is there;
//   the folder of CodeBreaker 4.0, when an update put the program into it;
//   "CodeBreaker data" beside the program, when that folder is there or the program is on a USB stick;
//   else CodeBreaker\ in the user's application data (~/.local/share/codebreaker on Linux).
struct Home {
    std::filesystem::path folder;
    bool travels = false;   // it goes with the program: on a USB stick, or its settings.json or data folder is beside it
};
const Home& home();
Home home_of(const std::filesystem::path& program);   // (the same for the one program at `program`)

// The licenses of CodeBreaker and of what others wrote in it: LICENSES.txt of a download (built in, perhaps: read it with core/fs.hpp), NOTICE of a
// checkout. Empty when there is neither.
std::filesystem::path licenses();

// The program this process is, for one that starts more of itself: the running file, or, when it was started as a part, that part's place
// (run_as, said once at the start of main).
void run_as(std::string_view file_name);
std::filesystem::path this_program();

}  // namespace cb::parts
