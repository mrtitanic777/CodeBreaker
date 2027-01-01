// FindPartProgram: the last part of the path, without its extension.
#include "PartProgram.hpp"

#include <algorithm>
#include <cctype>
#include <string>

PartProgram FindPartProgram(const char* startedAs) {
    std::string name = startedAs;
    name.erase(0, name.find_last_of("\\/") + 1);
    std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (name.ends_with(".exe")) {
        name.resize(name.size() - 4);
    }
    if (name == "judge") {
        return PartJudge;
    }
    if (name == "worker") {
        return PartWorker;
    }
    if (name == "decompiler") {
        return PartDecompiler;
    }
    return name == "pcodecheck" ? PartPcodeCheck : PartCodeBreaker;
}
