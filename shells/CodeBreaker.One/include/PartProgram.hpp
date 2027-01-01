// Which of the programs inside CodeBreaker.exe it was started as.
#pragma once

enum PartProgram { PartCodeBreaker, PartJudge, PartWorker, PartDecompiler, PartPcodeCheck };

// From the word it was started by: "C:\\Tools\\Judge.exe" is Judge; any other name is CodeBreaker itself.
PartProgram FindPartProgram(const char* startedAs);
