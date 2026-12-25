// AnswerRequests: Worker.exe's requests and answers (README.md), over any pair of streams.
#pragma once

#include <iosfwd>

// Answers `requests` until they end. The kernel must be started (KeInitialize, DcInitialize).
void AnswerRequests(std::istream& requests, std::ostream& answers);
