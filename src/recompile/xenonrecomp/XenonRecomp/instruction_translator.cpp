#include "recompile/xenonrecomp/XenonRecomp/instruction_translator.h"

namespace xenon_translate {
namespace {
thread_local Translator g_translator;
thread_local Counts g_counts;
thread_local FunctionWriter g_writer;
thread_local FilesWriter g_files;
thread_local FunctionLister g_lister;
}  // namespace

void set_function_lister(FunctionLister lister) { g_lister = std::move(lister); }
const FunctionLister& function_lister() { return g_lister; }

void set_files_writer(FilesWriter writer) { g_files = std::move(writer); }
const FilesWriter& files_writer() { return g_files; }

void set_function_writer(FunctionWriter writer) { g_writer = std::move(writer); }
const FunctionWriter& function_writer() { return g_writer; }

void set(Translator translator) { g_translator = std::move(translator); }
const Translator& current() { return g_translator; }
Counts& counts() { return g_counts; }

}  // namespace xenon_translate
