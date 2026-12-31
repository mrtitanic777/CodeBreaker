#include "mods.h"

#include "kernel/kernel.h"
#include "log.h"
#include "memory.h"

#include <algorithm>
#include <atomic>
#include <exception>
#include <format>
#include <map>
#include <mutex>
#include <utility>

namespace mods
{
    namespace
    {
        struct Waiting
        {
            std::string line;
            std::function<void(const std::string&)> answer;
        };
        struct State
        {
            std::mutex mutex;
            std::map<std::string, std::pair<std::string, Command>> commands; // name -> help, what it does
            std::vector<std::function<void(Call&)>> handlers;
            std::vector<Waiting> waiting;
            std::atomic<bool> any = false;   // a command waits or a handler exists
            std::atomic<bool> moved = false; // a mod calls Run itself
        };
        // (made at the first use: the mods register before main)
        State& S()
        {
            static State state;
            return state;
        }

        std::vector<std::string> Split(const std::string& line)
        {
            std::vector<std::string> words;
            bool quoted = false, open = false;
            for (const char c : line)
            {
                if (c == '"')
                {
                    if (!open)
                        words.emplace_back();
                    quoted = !quoted;
                    open = true;
                }
                else if (c == ' ' && !quoted)
                    open = false;
                else
                {
                    if (!open)
                        words.emplace_back();
                    open = true;
                    words.back() += c;
                }
            }
            return words;
        }

        std::string Execute(Call& call, const std::string& line)
        {
            const std::vector<std::string> words = Split(line);
            if (words.empty())
                return {};
            Command command;
            {
                State& s = S();
                std::lock_guard lock(s.mutex);
                if (const auto it = s.commands.find(words[0]); it != s.commands.end())
                    command = it->second.second;
                else if (words[0] == "help")
                {
                    std::string text;
                    for (const auto& [name, entry] : s.commands)
                        text += (text.empty() ? "" : "\n") + (entry.first.empty() ? name : entry.first);
                    return text;
                }
            }
            if (!command)
                return std::format("There is no command {}; help lists them", words[0]);
            try
            {
                return command(call, words);
            }
            catch (const std::exception&)
            {
                return std::format("{}: something is missing or not a number; help says how it is written", words[0]);
            }
        }

        void RunHere(PPCContext& context)
        {
            State& s = S();
            if (!s.any)
                return;
            std::vector<Waiting> waiting;
            std::vector<std::function<void(Call&)>> handlers;
            {
                std::lock_guard lock(s.mutex);
                waiting.swap(s.waiting);
                handlers = s.handlers;
                s.any = !handlers.empty();
            }
            // One thread at a time, and not again from inside a function a command calls.
            thread_local bool running = false;
            static std::mutex one;
            if (running)
            {
                std::lock_guard lock(s.mutex);
                s.waiting.insert(s.waiting.begin(), std::make_move_iterator(waiting.begin()), std::make_move_iterator(waiting.end()));
                s.any = true;
                return;
            }
            std::lock_guard lock(one);
            running = true;
            Call call(context);
            for (const auto& handler : handlers)
                handler(call);
            for (const Waiting& w : waiting)
            {
                const std::string answer = Execute(call, w.line);
                Log("Command: {}{}{}", w.line, answer.empty() ? "" : " -> ", answer);
                if (w.answer)
                    w.answer(answer);
            }
            running = false;
        }
    }

    uint32_t Call::Function(uint32_t address, std::initializer_list<uint32_t> arguments)
    {
        const PPCContext before = context_;
        PPCRegister* const registers[8] = { &context_.r3, &context_.r4, &context_.r5, &context_.r6,
                                            &context_.r7, &context_.r8, &context_.r9, &context_.r10 };
        size_t n = 0;
        for (const uint32_t argument : arguments)
            if (n < 8)
                registers[n++]->u64 = argument;
        // A frame of its own under the caller's, with room for the registers the called function keeps in it.
        context_.r1.u32 = (context_.r1.u32 - 0x100) & ~0xFu;
        guest::g_memory.Write32(context_.r1.u32, before.r1.u32);
        kernel::CallGuest(context_, address);
        const uint32_t result = context_.r3.u32;
        context_ = before;
        return result;
    }
    uint32_t Call::Read32(uint32_t address) { return guest::g_memory.Read32(address); }
    void Call::Write32(uint32_t address, uint32_t value) { guest::g_memory.Write32(address, value); }
    uint8_t* Call::Memory(uint32_t address) { return guest::g_memory.Translate(address); }

    bool AddCommand(const std::string& name, const std::string& help, Command command)
    {
        State& s = S();
        std::lock_guard lock(s.mutex);
        return s.commands.insert_or_assign(name, std::pair(help, std::move(command))).second;
    }

    bool AddFrameHandler(std::function<void(Call&)> handler)
    {
        State& s = S();
        std::lock_guard lock(s.mutex);
        s.handlers.push_back(std::move(handler));
        s.any = true;
        return true;
    }

    void Run(PPCContext& context)
    {
        S().moved = true;
        RunHere(context);
    }

    void Swap(PPCContext& context)
    {
        if (!S().moved)
            RunHere(context);
    }

    bool HaveCommands()
    {
        State& s = S();
        std::lock_guard lock(s.mutex);
        return !s.commands.empty();
    }

    void Submit(const std::string& line, std::function<void(const std::string&)> answer)
    {
        State& s = S();
        std::lock_guard lock(s.mutex);
        s.waiting.push_back({ line, std::move(answer) });
        s.any = true;
    }
}
