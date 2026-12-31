// The name a program was started by says which part it is; the parts inside are named one after the other.
#include "CbProgram.h"
#include "PartProgram.hpp"

#include <cstdint>
#include <cstdio>
#include <set>
#include <string>

int main() {
    bool right = FindPartProgram("C:\\Tools\\Judge.exe") == PartJudge && FindPartProgram("/opt/cb/Worker") == PartWorker &&
                 FindPartProgram("DECOMPILER.EXE") == PartDecompiler && FindPartProgram("pcodecheck") == PartPcodeCheck &&
                 FindPartProgram("C:\\judge\\CodeBreaker.exe") == PartCodeBreaker && FindPartProgram("") == PartCodeBreaker;
    if (!right) {
        std::puts("a program is taken for another");
    }
    std::set<std::string> names;
    std::uint32_t count = 0;
    while (const char* const name = CbProgram_GetPartName(count)) {
        names.insert(name);
        ++count;
    }
    if (count == 0 || names.size() != count || CbProgram_GetPartName(count + 1) != nullptr) {
        std::puts("the parts are not named once each");
        right = false;
    }
    return right ? 0 : 1;
}
