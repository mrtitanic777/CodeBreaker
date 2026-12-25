// OpenedProgram: a program being decompiled: its description, the analyses that are free, and each function's C once made.
#pragma once

#include "decompile/engine/session.hh"

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace Core {

class OpenedProgram {
public:
    explicit OpenedProgram(std::shared_ptr<const decompiler_session::Program> program);
    ~OpenedProgram();
    OpenedProgram(const OpenedProgram&) = delete;
    OpenedProgram& operator=(const OpenedProgram&) = delete;

    const decompiler_session::Program& Functions() const { return *program_; }
    // The function's text, made by this call or by another thread's that is at it.
    std::shared_ptr<const std::string> Decompile(std::size_t index);
    void DecompileAll(unsigned threads);
    void Discard();
    std::size_t DecompiledCount();
    std::size_t AnalysisCount();

private:
    struct Result {
        std::shared_ptr<const std::string> text;
        bool running = false;
    };
    std::unique_ptr<decompiler_session::Analyst> TakeAnalyst();
    std::string Run(std::size_t index);

    std::shared_ptr<const decompiler_session::Program> program_;
    std::mutex lock_;
    std::condition_variable finished_;
    std::vector<Result> results_;
    std::vector<std::unique_ptr<decompiler_session::Analyst>> free_;
    std::size_t analysts_ = 0;
};

}  // namespace Core
