/****************************************************************************
*
*                            Open Watcom Project
*
* Copyright (c) 2002-2026 The Open Watcom Contributors. All Rights Reserved.
*    Portions Copyright (c) 1983-2002 Sybase, Inc. All Rights Reserved.
*
*  ========================================================================
*
*    This file contains Original Code and/or Modifications of Original
*    Code as defined in and that are subject to the Sybase Open Watcom
*    Public License version 1.0 (the 'License'). You may not use this file
*    except in compliance with the License. BY USING THIS FILE YOU AGREE TO
*    ALL TERMS AND CONDITIONS OF THE LICENSE. A copy of the License is
*    provided with the Original Code and Modifications, and is also
*    available at www.sybase.com/developer/opensource.
*
*    The Original Code and all software distributed under the License are
*    distributed on an 'AS IS' basis, WITHOUT WARRANTY OF ANY KIND, EITHER
*    EXPRESS OR IMPLIED, AND SYBASE AND ALL CONTRIBUTORS HEREBY DISCLAIM
*    ALL SUCH WARRANTIES, INCLUDING WITHOUT LIMITATION, ANY WARRANTIES OF
*    MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE, QUIET ENJOYMENT OR
*    NON-INFRINGEMENT. Please see the License for the specific language
*    governing rights and limitations under the License.
*
*  ========================================================================
*
* Description:  the options of the assembler, and what is around its passes
*
****************************************************************************/

#include "build/x86masm/assembler.h"

#include <algorithm>
#include <string_view>

#include "build/x86masm/base.h"
#include "build/x86masm/files.h"
#include "build/x86masm/omfgenio.h"
#include "build/x86masm/omfobjre.h"
#include "build/x86masm/run.h"

namespace cb_wasm {

namespace {

constexpr int VERSION = 1300;   // __WASM__

using Variable = std::function<std::optional<std::string>(const char*)>;

// What this file keeps for a run.
struct State {
    std::string force_include;
    std::string source_module_name;
    std::string build_target;
    std::vector<std::string> include_folders;
    std::vector<std::string> constants;
    int fpu_type = DO_FP_EMULATION;
};

State& state() { return Run::part<State>(); }

void usage() {
    print_banner();
    run().out += "Usage: wasm [options] asm_file [options]\n";
    throw Stopped();
}

[[noreturn]] void bad_option(std::string_view option) {
    print_banner();
    run().out += "Unknown option - '" + std::string(option) + "'\n";
    throw Stopped();
}

bool is_name(std::string_view name) {
    if (!name.empty() && std::isdigit(static_cast<unsigned char>(name.front()))) return false;
    return std::all_of(name.begin(), name.end(), [](char c) {
        const int ch = static_cast<unsigned char>(c);
        return IS_VALID_ID_CHAR(ch) || ch == '.';
    });
}

// "NAME", "NAME=text" or "NAME#text"
void add_constant(std::string_view text) {
    const std::size_t end = text.find_first_of("=#");
    const std::string name(text.substr(0, end));
    std::string value(end == std::string_view::npos ? std::string_view() : text.substr(end + 1));
    if (value.empty()) value = "1";
    if (is_name(name)) {
        StoreConstant(name.c_str(), value.c_str(), false);   // (not to be defined again)
    } else {
        AsmError(SYNTAX_ERROR);
    }
}

void add_predefined(const std::string& name) { add_constant("__" + name + "__"); }

// The rest of an option: its characters one by one, any case.
class Letters {
public:
    explicit Letters(std::string_view option) : whole_(option), rest_(option.substr(1)) {}
    bool take(std::string_view word) {
        if (rest_.size() < word.size()) return false;
        for (std::size_t i = 0; i < word.size(); ++i) {
            if (std::tolower(static_cast<unsigned char>(rest_[i])) != word[i]) return false;
        }
        rest_.remove_prefix(word.size());
        return true;
    }
    // What comes after "=" (or without it): the rest of the option.
    std::string value() {
        if (!rest_.empty() && (rest_.front() == '=' || rest_.front() == '#')) rest_.remove_prefix(1);
        const std::string_view all = rest_;
        rest_ = {};
        if (all.size() > 1 && all.front() == '"' && all.back() == '"') return std::string(all.substr(1, all.size() - 2));
        return std::string(all);
    }
    int number() {
        const std::string text = value();
        if (text.empty() || !std::all_of(text.begin(), text.end(), [](char c) { return c >= '0' && c <= '9'; })) bad_option(whole_);
        return std::atoi(text.c_str());
    }
    bool at_end() const { return rest_.empty(); }
    void must_end() const {
        if (!rest_.empty()) bad_option(whole_);
    }
    std::string_view whole() const { return whole_; }

private:
    std::string_view whole_;
    std::string_view rest_;
};

char* kept(const std::string& text) { return text.empty() ? nullptr : MemStrdup(text.c_str()); }

void source_file(std::string_view text) {
    if (!run().source_name.empty()) Fatal(TOO_MANY_FILES);
    FileName name = file_name(text);
    if (name.extension.empty()) name.extension = ".asm";
    std::string module = name.name;
    ConvertModuleName(module.data());
    state().source_module_name = module;
    run().source_name = joined(name);
}

smode mode_of(std::string name, smode before) {
    std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    if (name == "MASM") return MODE_MASM6;
    if (name == "WATCOM") return MODE_WATCOM;
    if (name == "TASM") return static_cast<smode>(MODE_TASM | MODE_MASM5);
    if (name == "IDEAL") return static_cast<smode>(MODE_TASM | MODE_IDEAL);
    return before;
}

void processor(int cpu, Letters& rest) {
    bool on_stack = false;
    run().SWData.cpu = cpu;
    for (;;) {
        if (cpu >= 2 && rest.take("p")) {
            run().SWData.protect_mode = true;
        } else if (cpu >= 3 && rest.take("r")) {
        } else if (cpu >= 3 && rest.take("s")) {
            on_stack = true;
        } else {
            break;
        }
    }
    run().Options.watcom_params_passed_by_regs = !on_stack;
}

void option(std::string_view text) {
    Letters rest(text);
    global_options& to = run().Options;
    sw_data& processors = run().SWData;
    if (rest.take("zld")) {
        to.emit_dependencies = false;
    } else if (rest.take("zcm")) {
        to.mode_init = mode_of(rest.value(), to.mode_init);
    } else if (rest.take("zq") || rest.take("q")) {
        to.quiet = true;
    } else if (rest.take("zzo")) {
        to.mangle_stdcall = false;
    } else if (rest.take("zz")) {
        to.use_stdcall_at_number = false;
    } else if (rest.take("nc")) {
        to.code_class = kept(rest.value());
    } else if (rest.take("nd")) {
        to.data_seg = kept(rest.value());
    } else if (rest.take("nm")) {
        to.module_name = kept(rest.value());
        if (to.module_name != nullptr) ConvertModuleName(to.module_name);
    } else if (rest.take("nt")) {
        to.text_seg = kept(rest.value());
    } else if (rest.take("m")) {
        for (const char* const model : {"c", "f", "h", "l", "m", "s", "t"}) {
            if (rest.take(model)) {
                processors.mem_model = *model;
                rest.must_end();
                return;
            }
        }
        bad_option(text);
    } else if (rest.take("fpi87")) {
        state().fpu_type = NO_FP_EMULATION;
    } else if (rest.take("fpi")) {
        state().fpu_type = DO_FP_EMULATION;
    } else if (rest.take("fpc")) {
        state().fpu_type = NO_FP_ALLOWED;
    } else if (rest.take("fp0")) {
        processors.fpu = 1;
    } else if (rest.take("fp2")) {
        processors.fpu = 2;
    } else if (rest.take("fp3")) {
        processors.fpu = 3;
    } else if (rest.take("fp5")) {
        processors.fpu = 5;
    } else if (rest.take("fp6")) {
        processors.fpu = 6;
    } else if (rest.take("fe")) {
        if (const std::string name = rest.value(); !name.empty()) run().error_name = name;
    } else if (rest.take("fr")) {
        run().error_name = rest.value();   // (without a name: no file)
    } else if (rest.take("fi")) {
        state().force_include = rest.value();
    } else if (rest.take("fl")) {
        run().listing_name = rest.value();
        to.write_listing = !run().listing_name.empty();
    } else if (rest.take("fo")) {
        run().object_name = rest.value();
    } else if (rest.take("bt")) {
        state().build_target = rest.value();
    } else if (rest.take("0")) {
        processor(0, rest);
    } else if (rest.take("1")) {
        processor(1, rest);
    } else if (rest.take("2")) {
        processor(2, rest);
    } else if (rest.take("3")) {
        processor(3, rest);
    } else if (rest.take("4")) {
        processor(4, rest);
    } else if (rest.take("5")) {
        processor(5, rest);
    } else if (rest.take("6")) {
        processor(6, rest);
    } else if (rest.take("cx")) {
        to.symbols_nocasesensitive = false;
    } else if (rest.take("c")) {
        to.output_comment_data_in_code_records = false;
    } else if (rest.take("d+")) {
    } else if (rest.take("d0")) {
        to.debug_info = false;
    } else if (rest.take("d1") || rest.take("d2") || rest.take("d3")) {
        to.debug_info = true;
    } else if (rest.take("d")) {
        if (const std::string constant = rest.value(); !constant.empty()) state().constants.push_back(constant);
    } else if (rest.take("ee")) {
        to.stop_at_end = true;
    } else if (rest.take("e")) {
        to.error_limit = rest.number();
    } else if (rest.take("i")) {
        if (const std::string folder = rest.value(); !folder.empty()) state().include_folders.push_back(folder);
    } else if (rest.take("j") || rest.take("s")) {
        to.sign_value = true;
    } else if (rest.take("od")) {
        to.optimization = false;
    } else if (rest.take("of+")) {
        to.trace_stack = 2;
    } else if (rest.take("of")) {
        to.trace_stack = 1;
    } else if (rest.take("o")) {
        to.allow_c_octals = true;
    } else if (rest.take("we")) {
        to.warning_error = true;
    } else if (rest.take("wx")) {
        to.warning_level = 4;
    } else if (rest.take("w")) {
        to.warning_level = rest.number();
    } else if (rest.take("?") || rest.take("h")) {
        usage();
    } else {
        bad_option(text);
    }
    rest.must_end();
}

void argument(std::string_view text) {
    if (text.empty()) return;
    if (text.front() == '-' || text.front() == '/') {
        option(text);
    } else if (text.front() == '@') {
        bad_option(text);   // (options in a file)
    } else {
        source_file(text);
    }
}

void build_target() {
    std::string target = state().build_target.empty() ? "NT" : state().build_target;
    std::transform(target.begin(), target.end(), target.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    state().build_target = target;
    add_predefined(target);
    if (target == "DOS") {
        add_predefined("MSDOS");
    } else if (target == "QNX" || target == "LINUX" || target == "BSD") {
        add_predefined("UNIX");
    }
}

// The options' values, once all are read.
void settle() {
    sw_data& to = run().SWData;
    if (to.mem_model > 0 && to.cpu < 0) {
        to.cpu = to.mem_model == 'f' ? 3 : 0;
        if (to.mem_model == 'f') to.protect_mode = true;
    }
    to.fpt = state().fpu_type;
}

void add_include_folders(const Variable& variable) {
    for (const std::string& folder : state().include_folders) AddItemToIncludePath(folder.c_str(), nullptr);
    const FileName source = file_name(run().source_name);
    AddItemToIncludePath((source.drive + source.folder).c_str(), nullptr);
    for (const std::string& name : {state().build_target + "_INCLUDE", std::string("INCLUDE")}) {
        if (const std::optional<std::string> folders = variable(name.c_str())) AddItemToIncludePath(folders->c_str(), nullptr);
    }
}

void set_processor_constants() {
    if (run().SWData.cpu >= 3) add_predefined(run().Options.watcom_params_passed_by_regs ? "REGISTER" : "STACK");
    switch (run().SWData.fpt) {
        case DO_FP_EMULATION: add_predefined("FPI"); break;
        case NO_FP_EMULATION: add_predefined("FPI87"); break;
        case NO_FP_ALLOWED: add_predefined("FPC"); break;
        default: break;
    }
}

void queue_directive(asm_token token) {
    char buffer[MAX_KEYWORD_LEN + 2];
    buffer[0] = '.';
    GetInsString(token, buffer + 1);
    InputQueueLine(buffer);
}

// The processor's directive (the assembler is in MASM's mode while it reads these).
void queue_processor() {
    const bool is_protected = run().SWData.protect_mode;
    switch (run().SWData.cpu) {
        case 0: queue_directive(T_DOT_8086); break;
        case 1: queue_directive(T_DOT_186); break;
        case 2: queue_directive(is_protected ? T_DOT_286P : T_DOT_286); break;
        case 3: queue_directive(is_protected ? T_DOT_386P : T_DOT_386); break;
        case 4: queue_directive(is_protected ? T_DOT_486P : T_DOT_486); break;
        case 5: queue_directive(is_protected ? T_DOT_586P : T_DOT_586); break;
        case 6: queue_directive(is_protected ? T_DOT_686P : T_DOT_686); break;
        default: break;
    }
}

void queue_coprocessor() {
    const sw_data& of = run().SWData;
    if (of.fpt == NO_FP_ALLOWED) {
        queue_directive(T_DOT_NO87);
        return;
    }
    switch (of.fpu) {
        case 0: queue_directive(T_DOT_NO87); return;
        case 1: queue_directive(T_DOT_8087); return;
        case 2: queue_directive(T_DOT_287); return;
        case 3:
        case 5:
        case 6: queue_directive(T_DOT_387); return;
        default: break;
    }
    if (of.cpu >= 3) {   // (none named: the processor's)
        queue_directive(T_DOT_387);
    } else if (of.cpu == 2) {
        queue_directive(T_DOT_287);
    } else if (of.cpu >= 0) {
        queue_directive(T_DOT_8087);
    }
}

void queue_model() {
    const char* model = nullptr;
    switch (run().SWData.mem_model) {
        case 'c': model = ".MODEL COMPACT"; break;
        case 'f': model = ".MODEL FLAT"; break;
        case 'h': model = ".MODEL HUGE"; break;
        case 'l': model = ".MODEL LARGE"; break;
        case 'm': model = ".MODEL MEDIUM"; break;
        case 's': model = ".MODEL SMALL"; break;
        case 't': model = ".MODEL TINY"; break;
        default: return;
    }
    InputQueueLine(model);
}

void set_defaults() {
    global_options& to = run().Options;
    to.output_comment_data_in_code_records = true;
    to.symbols_nocasesensitive = true;
    to.error_limit = 20;
    to.warning_level = 2;
    to.emit_dependencies = true;
    to.use_stdcall_at_number = true;
    to.mangle_stdcall = true;
    to.watcom_params_passed_by_regs = true;
    to.mode_init = MODE_WATCOM;
    to.mode = MODE_WATCOM;
    to.optimization = true;
}

void begin(const std::vector<std::string>& arguments, const Variable& variable) {
    set_defaults();
    ObjRecInit();
    add_constant("__WASM__=" + std::to_string(VERSION));
    if (const std::optional<std::string> force = variable("FORCE")) state().force_include = *force;
    for (const std::string& one : arguments) argument(one);
    build_target();
    settle();
    for (const std::string& one : state().constants) add_constant(one);
    if (run().source_name.empty()) usage();
    add_include_folders(variable);
    set_processor_constants();
    print_banner();
    run().source = open_source(run().source_name.c_str());
    if (run().source == nullptr) Fatal(CANNOT_OPEN_FILE, run().source_name.c_str());
    ObjWriteOpen();
    if (!run().error_name.empty()) remove_file(file_named(run().error_name, ERR_EXT));
}

void write_messages() {
    if (!run().errors.empty() && !run().error_name.empty()) write_file(file_named(run().error_name, ERR_EXT), run().errors);
    if (!run().listing.empty()) write_file(file_named(run().listing_name, LST_EXT), run().listing);
}

}  // namespace

const char* GetModuleName() {
    return run().Options.module_name != nullptr ? run().Options.module_name : state().source_module_name.c_str();
}

std::string file_named(const std::string& pattern, const char* extension) {
    const FileName source = file_name(run().source_name);
    FileName name = file_name(pattern);
    if (name.name.empty() || name.name == "*") name.name = source.name;
    if (name.extension.empty()) name.extension = extension;
    return joined(name);
}

void ConvertModuleName(char* module_name) {
    for (char* p = module_name; *p != '\0'; ++p) {
        const int c = static_cast<unsigned char>(*p);
        if (!IS_VALID_ID_CHAR(c)) *p = '_';
    }
    if (std::isdigit(static_cast<unsigned char>(module_name[0]))) module_name[0] = '_';
}

void CmdlParamsInit() {
    run().Code->use32 = false;   // (a segment is one of 16 bits unless told otherwise)
    run().Code->info.cpu = run().ModuleInfo.cpu_init;
    run().ModuleInfo.def_use32 = run().ModuleInfo.def_use32_init;
    PushLineQueue();
    queue_processor();
    queue_coprocessor();
    queue_model();
    global_options& to = run().Options;
    if ((to.mode_init & MODE_TASM) != 0) InputQueueLine((to.mode_init & MODE_IDEAL) != 0 ? "IDEAL" : "MASM");
    to.mode = static_cast<smode>(to.mode_init & ~(MODE_TASM | MODE_IDEAL));
    to.locals_prefix[0] = '@';
    to.locals_prefix[1] = '@';
    to.locals_len = 0;
    if (!state().force_include.empty()) InputQueueFile(state().force_include.c_str());
}

Result assemble(const std::vector<std::string>& arguments, const Variable& variable) {
    Run whole;
    Result result;
    bool is_open = false;
    try {
        begin(arguments, variable);
        is_open = true;
        WriteObjModule();
        result.exit_code = static_cast<int>(whole.Options.error_count);   // (so many errors, as Open Watcom returns)
        ObjWriteClose(!whole.write_to_file || whole.Options.error_count > 0);
    } catch (const Stopped& stopped) {
        result.exit_code = stopped.exit_code;
        if (is_open) remove_file(file_named(whole.object_name, OBJ_EXT));
    }
    write_messages();
    result.out = std::move(whole.out);
    result.err = std::move(whole.err);
    return result;
}

}  // namespace cb_wasm
