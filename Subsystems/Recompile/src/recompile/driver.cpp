// recompile/driver.cpp -- see driver.hpp.
#include "recompile/driver.hpp"

#include <algorithm>
#include <format>
#include <memory>
#include <mutex>
#include <map>
#include <optional>
#include <set>
#include <string_view>

#include "core/error.hpp"
#include "core/parallel.hpp"

namespace cb::recompile::driver {
namespace {

constexpr std::uint32_t kSectionCode = 0x00000020, kSectionExecute = 0x20000000;
constexpr std::uint32_t kDriverNop = 0x60000000, kDriverBlr = 0x4E800020;

void put_word(Bytes& bytes, std::size_t at, std::uint32_t w) {
    bytes[at] = static_cast<std::uint8_t>(w >> 24);
    bytes[at + 1] = static_cast<std::uint8_t>(w >> 16);
    bytes[at + 2] = static_cast<std::uint8_t>(w >> 8);
    bytes[at + 3] = static_cast<std::uint8_t>(w);
}

std::uint32_t address_of(const config::Addresses& addresses, const std::string& key) {
    const auto it = addresses.find(key);
    return it == addresses.end() ? 0 : it->second;
}

discover::Helpers helpers_of(const config::Addresses& a) {
    discover::Helpers h;
    h.restgprlr_14 = address_of(a, "restgprlr_14_address");
    h.savegprlr_14 = address_of(a, "savegprlr_14_address");
    h.restfpr_14 = address_of(a, "restfpr_14_address");
    h.savefpr_14 = address_of(a, "savefpr_14_address");
    h.restvmx_14 = address_of(a, "restvmx_14_address");
    h.savevmx_14 = address_of(a, "savevmx_14_address");
    h.restvmx_64 = address_of(a, "restvmx_64_address");
    h.savevmx_64 = address_of(a, "savevmx_64_address");
    return h;
}

Written write_program_with(const config::Title& title, disassemble::Disassembler& dis, const Options& options, const Workers& make, std::size_t threads);

}  // namespace

// The register settings, as config::kRegisterSettings gives them.
emit::Settings register_settings() {
    emit::Settings s;
    const std::map<std::string_view, bool*> fields = {
        {"skip_lr", &s.skip_lr},
        {"skip_msr", &s.skip_msr},
        {"ctr_as_local", &s.ctr_as_local},
        {"xer_as_local", &s.xer_as_local},
        {"reserved_as_local", &s.reserved_as_local},
        {"cr_as_local", &s.cr_as_local},
        {"non_argument_as_local", &s.non_argument_as_local},
        {"non_volatile_as_local", &s.non_volatile_as_local},
    };
    for (const config::RegisterSetting& r : config::kRegisterSettings) *fields.at(r.key) = r.value;
    return s;
}

WordDecoder sleigh_words(const pcode_emit::Translator& translator) {
    return [&translator](std::uint32_t address, std::uint32_t word) {
        const decompile::sleigh::Instruction i = translator.read(address, word);
        emit::Word w;
        w.word = word;
        w.decoded = i.length != 0;
        if (w.decoded) {
            w.mnemonic = i.mnemonic;
            w.operands = i.operands;
            // (b to the next instruction does not: it goes on there, into the next function when it is the last word, as
            // the writer's fall-through writes it; the translator alone takes it for the next instruction of the same one)
            w.ends_flow = ((word & 0xFC000003) == 0x48000000 && word != 0x48000004) || word == 0x4E800020 || word == 0x4E800420;
        } else {
            w.operands = std::format(".long 0x{:08X}", word);
        }
        return w;
    };
}

discover::Memory loaded_memory(const config::Title& title) {
    discover::Memory m;
    m.base = title.base;
    m.bytes = title.memory;
    for (const config::ImportRecord& r : title.imports) {
        if (r.address < m.base || std::uint64_t{r.address} - m.base + (r.thunk ? 16 : 4) > m.bytes.size()) continue;
        const std::size_t at = r.address - m.base;
        std::reverse(m.bytes.begin() + static_cast<std::ptrdiff_t>(at), m.bytes.begin() + static_cast<std::ptrdiff_t>(at) + 4);
        if (!r.thunk) continue;
        for (std::size_t i = 0; i < 3; ++i) put_word(m.bytes, at + 4 * i, kDriverNop);
        put_word(m.bytes, at + 12, kDriverBlr);
    }
    for (const discover::Image::Section& s : title.image.sections) {
        m.sections.push_back({s.name, s.va, static_cast<std::uint32_t>(s.bytes.size()), (s.characteristics & (kSectionCode | kSectionExecute)) != 0});
    }
    std::stable_sort(m.sections.begin(), m.sections.end(), [](const auto& a, const auto& b) { return a.va < b.va; });
    return m;
}

Written write_program(const config::Title& title, disassemble::Disassembler& dis, const Options& options, const emit::Translator& translate,
                      const WordDecoder& decode) {
    // one thread: the translator and decoder handed in may share a reader
    return write_program_with(title, dis, options, [&] { return Worker{translate, decode, {}}; }, 1);
}

Written write_program(const config::Title& title, disassemble::Disassembler& dis, const Options& options, const Workers& make) {
    return write_program_with(title, dis, options, make, static_cast<std::size_t>(parallel::workers()));
}

namespace {

Written write_program_with(const config::Title& title, disassemble::Disassembler& dis, const Options& options, const Workers& make, std::size_t threads) {
    Written out;
    // the workers: the first one (the function list's decoder too) made here, the others as a thread first needs one
    std::vector<std::unique_ptr<Worker>> made;
    made.push_back(std::make_unique<Worker>(make()));
    const WordDecoder& decode = made.front()->decode;
    const discover::Memory memory = loaded_memory(title);

    // the configuration, as data
    config::SwitchTables case_tables;   // (as the configuration reads the table file: the last at a base)
    std::map<std::uint32_t, const config::SwitchEntry*> tables;   // (as the writer does: the first)
    for (const config::SwitchEntry& e : options.switches) {
        case_tables.insert_or_assign(e.base, e.labels);
        tables.emplace(e.base, &e);
    }
    const config::Configuration facts = options.facts ? *options.facts : config::configure(title, dis, case_tables);
    const emit::Settings settings = options.settings ? *options.settings : register_settings();

    // the function list
    discover::Symbols imports;
    for (const config::ImportRecord& r : title.imports) {
        if (r.thunk) imports.add(r.address, 16, r.name);
    }
    discover::ListOptions list;
    list.helpers = helpers_of(facts.addresses);
    for (const config::ExtraFunction& f : facts.functions) list.functions.emplace(f.address, f.size);
    for (const auto& [base, e] : tables) list.case_labels.insert(e->labels.begin(), e->labels.end());
    list.symbol_suffix = options.symbol_suffix;
    list.function_suffix = options.suffix_function_names ? options.symbol_suffix : std::string();
    list.non_volatile_as_local = settings.non_volatile_as_local;
    list.invalid_words = options.invalid_words;
    list.decodes = [&decode](std::uint32_t word) { return decode(0, word).decoded; };
    discover::FunctionList found = discover::function_list(memory, std::move(imports), list);
    out.log = std::move(found.log);
    if (title.image.entry != 0) {
        if (discover::Symbols::Symbol* entry = found.symbols.find(title.image.entry)) entry->name = "_xstart" + options.symbol_suffix;
    }

    // `--limit`: only the first functions are written, and only they and the import thunks are named, so a call to another goes through
    // the indirect-call table (the project paths never set a limit)
    const std::size_t count = options.limit ? std::min(*options.limit, found.functions.size()) : found.functions.size();
    std::set<std::uint32_t> kept;
    if (options.limit) {
        for (std::size_t i = 0; i < count; ++i) kept.insert(found.functions[i].base);
        for (const config::ImportRecord& r : title.imports) {
            if (r.thunk) kept.insert(r.address);
        }
    }
    const auto named = [&](std::uint32_t address) { return !options.limit || kept.contains(address); };

    // the program as the writer sees it
    emit::Program program;
    for (const auto& [address, symbol] : found.symbols) {
        if (named(address)) program.functions.emplace(address, symbol.name);
    }
    for (const auto& [base, e] : tables) {
        if (!e->reg) throw ParseError("switch tables", 0, 0, std::format("the switch at 0x{:X} has no `r`", base));
        program.switch_tables.emplace(base, emit::SwitchTable{*e->reg, e->labels});
    }
    program.setjmp = address_of(facts.addresses, "setjmp_address");
    program.longjmp = address_of(facts.addresses, "longjmp_address");
    program.hooks = options.hooks;
    program.relocatable = options.relocatable;

    emit::Layout layout;
    layout.image_base = memory.base;
    layout.image_size = memory.bytes.size();
    std::uint64_t code_min = ~std::uint64_t{0}, code_max = 0;
    for (const discover::Memory::Section& s : memory.sections) {
        if (!s.code) continue;
        code_min = std::min<std::uint64_t>(code_min, s.va);
        code_max = std::max<std::uint64_t>(code_max, std::uint64_t{s.va} + s.size);
    }
    layout.code_begin = code_min;
    layout.code_end = code_max;
    for (const auto& [address, symbol] : found.symbols) {
        if (named(address)) layout.symbols.emplace_back(address, symbol.name);
    }
    layout.symbol_suffix = options.symbol_suffix;
    layout.context_header = options.context_header;

    const std::vector<discover::ListedFunction>& functions = found.functions;
    out.functions = count;
    // each function's text, warnings and declined word, by its index: the log and the error in function order, whatever thread wrote it
    std::vector<std::string> texts(count);
    std::vector<std::vector<std::string>> warnings(count);
    std::vector<std::string> declined_by(count);
    // the workers free for a function, each with its own copy of the program (its translator; its warnings into the function's)
    struct Slot {
        Worker* worker;
        emit::Program program;
        std::vector<std::string>* warnings = nullptr;
    };
    std::vector<std::unique_ptr<Slot>> slots, free;
    std::mutex lock;
    const auto slot_for = [&](Worker* w) {
        auto s = std::make_unique<Slot>(Slot{w, program});
        s->program.translate = w->translate;
        s->program.warn = [s = s.get()](const std::string& line) { s->warnings->push_back(line); };
        return s;
    };
    free.push_back(slot_for(made.front().get()));
    const auto take = [&]() -> Slot* {
        {
            std::lock_guard g(lock);
            if (!free.empty()) {
                slots.push_back(std::move(free.back()));
                free.pop_back();
                return slots.back().get();
            }
        }
        auto w = std::make_unique<Worker>(make());   // (outside the lock: a translator reads its description)
        std::lock_guard g(lock);
        made.push_back(std::move(w));
        slots.push_back(slot_for(made.back().get()));
        return slots.back().get();
    };
    const auto give_back = [&](Slot* s) {
        std::lock_guard g(lock);
        const auto it = std::find_if(slots.begin(), slots.end(), [s](const auto& p) { return p.get() == s; });
        free.push_back(std::move(*it));
        slots.erase(it);
    };
    const auto write = [&](std::size_t i, Slot& slot) {
        const WordDecoder& decode = slot.worker->decode;
        slot.warnings = &warnings[i];
        const discover::ListedFunction& listed = functions[i];
        emit::Function fn;
        fn.base = listed.base;
        fn.size = listed.size;
        const discover::Symbols::Symbol* symbol = found.symbols.find(listed.base);
        fn.name = symbol != nullptr ? symbol->name : std::format("sub_{:X}{}", listed.base, list.function_suffix);
        fn.words.reserve(listed.size / 4);
        for (std::uint64_t at = listed.base; at < std::uint64_t{listed.base} + listed.size; at += 4) {
            fn.words.push_back(decode(static_cast<std::uint32_t>(at), memory.word(at)));
        }
        fn.word_after = memory.word(std::uint64_t{listed.base} + listed.size);
        fn.registers.non_argument_as_local = settings.non_argument_as_local;
        fn.registers.non_volatile_as_local = settings.non_volatile_as_local && !found.non_volatile_in_context.contains(listed.base);
        fn.registers.cr_as_local = settings.cr_as_local;
        fn.registers.ctr_as_local = settings.ctr_as_local;
        fn.registers.xer_as_local = settings.xer_as_local;
        fn.registers.reserved_as_local = settings.reserved_as_local;
        fn.registers.skip_lr = settings.skip_lr;
        fn.registers.skip_msr = settings.skip_msr;
        std::uint32_t declined = 0;
        std::optional<std::string> text = emit::write_function(fn, slot.program, &declined);
        if (!text) {
            // every function is written before the error, so that it names each word the translator declines, not the first
            const emit::Word& word = fn.words[(declined - fn.base) / 4];
            declined_by[i] = std::format("{} (0x{:X}): {:08X} at {:X} ({} {})", fn.name, fn.base, memory.word(declined), declined, word.mnemonic,
                                         word.operands);
            return;
        }
        texts[i] = std::move(*text);
    };
    const auto write_one = [&](std::size_t i) {
        Slot* slot = take();
        try {
            write(i, *slot);
        } catch (...) {
            give_back(slot);
            throw;
        }
        give_back(slot);
    };
    if (threads <= 1 || count < 2) {
        for (std::size_t i = 0; i < count; ++i) write_one(i);
    } else {
        parallel::ThreadPool pool(std::min(threads, count) - 1);   // (the calling thread writes too)
        parallel::parallel_for(pool, count, write_one);
    }
    for (const std::unique_ptr<Worker>& w : made) {
        if (w->finish) w->finish();
    }
    std::vector<std::string> declines;   // the functions with a word the translator declines, and the word
    for (std::size_t i = 0; i < count; ++i) {
        for (std::string& line : warnings[i]) out.log.push_back(std::move(line));
        if (!declined_by[i].empty()) declines.push_back(std::move(declined_by[i]));
    }
    out.files = emit::write_files(settings, layout, count, [&](std::size_t i) { return std::move(texts[i]); });
    if (!declines.empty()) {
        std::string shown;
        for (std::size_t i = 0; i < declines.size() && i < 20; ++i) shown += (i ? "; " : "") + declines[i];
        if (declines.size() > 20) shown += std::format("; and {} more", declines.size() - 20);
        throw ToolError("recompile", 0, "",
                        std::format("the instruction translator declines a word of {} function{}: {}", declines.size(), declines.size() == 1 ? "" : "s", shown));
    }
    return out;
}

}  // namespace

}  // namespace cb::recompile::driver
