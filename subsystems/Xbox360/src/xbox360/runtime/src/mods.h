#pragma once

#include <ppc_config.h>
#include <ppc_context.h>
#include "ppc_lookup.h"

#include <cstdint>
#include <functional>
#include <initializer_list>
#include <string>
#include <vector>

// A converted title's own additions: the .cpp files in the project's mods/ folder, built into the program (x360.cmake).
//
//   #include "mods.h"
//   static const bool added = mods::AddCommand("lives", "lives <n>: sets the lives left",
//       [](mods::Call& call, const std::vector<std::string>& words) {
//           call.Write32(0x82345678, std::stoul(words.at(1)));
//           return std::string("done");
//       });
//
// The key left of 1 opens a prompt in the window for the commands (gpu/host_panel.h); without any, it is the title's as
// before. A command runs on a thread of the title's, once a frame: the one that shows its pictures (VdSwap), until a mod
// calls Run from a better place. For that, or to change what the title does, a mod defines one of the title's functions
// itself (PPC_FUNC(sub_82091234)); the title's own version stays callable as __imp__sub_82091234.
namespace mods
{
    // What a command or a frame handler can do in the title.
    class X360_API Call
    {
    public:
        explicit Call(PPCContext& context) : context_(context) {}
        // One of the title's functions, by its address, with up to 8 integers; returns r3. The registers are as before
        // afterwards. Only on this thread and while the command runs.
        uint32_t Function(uint32_t address, std::initializer_list<uint32_t> arguments = {});
        static uint32_t Read32(uint32_t address);
        static void Write32(uint32_t address, uint32_t value);
        static uint8_t* Memory(uint32_t address); // big-endian, as the title sees it

    private:
        PPCContext& context_;
    };

    // `words`: what was typed, split at spaces ("..." keeps them); words[0] is the command. Returns the answer to show.
    using Command = std::function<std::string(Call& call, const std::vector<std::string>& words)>;
    X360_API bool AddCommand(const std::string& name, const std::string& help, Command command);
    // Called every frame, where the commands run.
    X360_API bool AddFrameHandler(std::function<void(Call& call)> handler);

    // Runs the waiting commands and the frame handlers here. A mod that calls it from a function of the title's (its game
    // loop's, best) moves them there.
    X360_API void Run(PPCContext& context);

    // The runtime's side: the thread that shows the title's pictures; and the prompt's line, answered through `answer`.
    void Swap(PPCContext& context);
    bool HaveCommands();
    void Submit(const std::string& line, std::function<void(const std::string&)> answer);
}
