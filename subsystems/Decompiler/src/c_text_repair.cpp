// decompile/c_text_repair.cpp -- the last step of a 32-bit function's C: what the decompiler writes in words C has not, or has for something else,
// said the way C says it. Each was met in a program of Windows NT 4 whose C did not build, or built and meant another thing.
#include <format>
#include <set>
#include <string>
#include <string_view>

#include "core/regex.hpp"
#include "core/text.hpp"
#include "decompile/c_text_internal.hpp"

namespace cb::decompile::c_text {

// The thread's block (the processor's, in the kernel) as the variable the decompiler reads and writes it through: nothing set it, and the first store
// went to an address nobody gave. Its own address is a word of it: every form -- `*v`, `v[9]`, `v->f_24 = x`, `v + 0x18` -- then means what it did.
std::string with_fs_base(std::string text) {
    static const Regex declared(R"(\n( +)(\w[\w ]*?)( ?\**)unaff_FS_OFFSET;)");
    if (text.find("unaff_FS_OFFSET") == std::string::npos) return text;
    return declared.replace_all(text, [](const RegexMatch& m) {
        const std::string type(m.group(2)), stars(text::trim(m.group(3)));
        if (type == "return") return std::string(m.group(0));   // (`return *unaff_FS_OFFSET;` declares nothing: NTOSKRNL's RtlpGetRegistrationHead)
        return std::format("\n{}{} {}unaff_FS_OFFSET = ({}{})fs_base();", m.group(1), type, stars, type, stars.empty() ? "" : " " + stars);
    });
}

// `mov eax, fs:[18h]` in a program, `fs:[1Ch]` in the kernel, which the code segment's ring tells apart.
std::string fs_base_helper() {
    return "static uint4 fs_base(void)\n{\n  uint4 value;\n#if defined(__GNUC__) && !defined(_MSC_VER)\n"
           "  __asm__(\"movl %%cs, %0; testb $3, %b0; movl $0x18, %0; jnz 1f; movl $0x1c, %0; 1: movl %%fs:(%0), %0\" : \"=q\"(value));\n#else\n"
           "  __asm {\n    mov ax, cs\n    test al, 3\n    mov eax, 18h\n    jnz user\n    mov eax, 1Ch\n  user:\n    mov eax, fs:[eax]\n    mov value, eax\n  }\n#endif\n  return value;\n}\n";
}

std::string with_c_words(std::string text) {
    const auto has = [&](std::string_view what) { return text.find(what) != std::string::npos; };
    // called through a place that holds a number: `(*(xunknown4 *)_f.xStack_14)(a, b)`
    if (has("4 *)")) {
        static const Regex called(R"(\(\*\((?:xunknown4|u?int4) \*\)([A-Za-z_]\w*(?:(?:\.|->)\w+)*)\)\()");
        text = called.replace_all(text, [](const RegexMatch& m) { return std::format("(*(code *){})(", m.group(1)); });
    }
    // a field of what a number points at: the cast is of the number, not of the field
    if (has("_f.")) {
        static const Regex field(R"((\(\w+ \*\)_f\.[xiu]Stack_\w+)->)");
        text = field.replace_all(text, [](const RegexMatch& m) { return std::format("({})->", m.group(1)); });
    }
    // (the decompiler's name for what the stack pointer points at: `*(BADSPACEBASE **)(p + 8) = ...`)
    if (has("BADSPACEBASE")) text = text::replace_all(text, "BADSPACEBASE", "uint1");
    // a byte of code is a byte, and `p[3]` of a pointer to code the third
    if (has("(code)")) text = text::replace_all(text, "(code)", "(uint1)");
    if (has("code *")) {
        static const Regex pointer(R"(\bcode \* ?(\w+);)"), held(R"(((?:_f\.)?\b(\w+))\[)"), loose(R"(\n( +)code (\w+);)");
        std::set<std::string> pointers;
        pointer.replace_all(text, [&](const RegexMatch& m) { return pointers.emplace(m.group(1)), std::string(m.group(0)); });
        if (!pointers.empty())
            text = held.replace_all(text, [&](const RegexMatch& m) { return pointers.contains(std::string(m.group(2))) ? std::format("((uint1 *){})[", m.group(1)) : std::string(m.group(0)); });
        text = loose.replace_all(text, [](const RegexMatch& m) { return std::format("\n{}uint1 {};", m.group(1), m.group(2)); });
    }
    // four bytes moved at once as an array of them: `*(xunknown1 (*) [4])a3 = _f.axStack_58;`
    if (has(" (*) [")) {
        static const Regex moved(R"(\n( *)([^\n;=]+) = ([^\n;=]+);)"), array(R"(^\*\(\w*?([1248]) +\(\*\) ?\[(\d+)\]\)(.+)$)"), local(R"(^(?:_f\.)?a\w*Stack_\w+$)");
        text = moved.replace_all(text, [](const RegexMatch& m) {
            std::int64_t bytes = 0;
            const std::string sides[] = {std::string(m.group(2)), std::string(m.group(3))};
            for (const std::string& side : sides)
                array.replace_all(side, [&](const RegexMatch& a) {
                    bytes = text::parse_int<std::int64_t>(a.group(1), 10).value_or(0) * text::parse_int<std::int64_t>(a.group(2), 10).value_or(0);
                    return std::string();
                });
            if (bytes != 1 && bytes != 2 && bytes != 4 && bytes != 8) return std::string(m.group(0));
            std::string made[2];
            for (int i = 0; i < 2; ++i) {
                made[i] = array.replace_all(sides[i], [&](const RegexMatch& a) { return std::format("*(int{} *){}", bytes, a.group(3)); });
                if (made[i] == sides[i] && local.test(sides[i])) made[i] = std::format("*(int{} *){}", bytes, sides[i]);
                if (made[i] == sides[i]) return std::string(m.group(0));
            }
            return std::format("\n{}{} = {};", m.group(1), made[0], made[1]);
        });
    }
    if (has("*(int4)_exception_info()")) text = text::replace_all(text, "*(int4)_exception_info()", "*(int4 *)_exception_info()");
    // LTR and STR have one name between them
    if (has("TaskRegister(")) {
        static const Regex task(R"(\bTaskRegister\(( *\))?)");
        text = task.replace_all(text, [](const RegexMatch& m) { return std::string(m.group(1)).empty() ? std::string("load_task_register(") : std::string("store_task_register()"); });
    }
    // and so have LLDT and SLDT
    if (has("LocalDescriptorTableRegister(")) {
        static const Regex table(R"(\bLocalDescriptorTableRegister\(( *\))?)");
        text = table.replace_all(text, [](const RegexMatch& m) { return std::string(m.group(1)).empty() ? std::string("load_local_table_register(") : std::string("store_local_table_register()"); });
    }
    // The stack pointer a function came in with, kept in memory: what setjmp does, and the kernel where it leaves a thread. (Counted from, it may be any word of
    // the stack, and stays as it is: NTBACKUP's ChecksumRoutine)
    if (has("register0x00000010")) {
        static const Regex kept(R"(\n( +[\w.]*(?:->|\.|Ram[0-9a-f]{8})[\w.]* = )((?:\([\w ]+\*?\))?)register0x00000010;)");
        text = kept.replace_all(text, [](const RegexMatch& m) { return std::format("\n{}{}stack_on_entry();", m.group(1), m.group(2)); });
    }
    // The C library's own copy of a word the compiler keeps for itself: no C compiler lets it be defined, and every use is the compiler's. (MAPI32)
    if (has(" _abnormal_termination(void)\n")) text = text::replace_all(text, " _abnormal_termination(void)\n", " library_abnormal_termination(void)\n");
    // Outside a `__finally` the compiler has no such word. The code of one that is called like any function is called when nothing went wrong: 0.
    if (has("_abnormal_termination(") && !has("__finally")) {
        static const Regex asked(R"(((?:[=(!&|] *(?:\([\w *]+\))?|\n +))_abnormal_termination\([^()]*\))");
        text = asked.replace_all(text, [](const RegexMatch& m) { return std::string(m.group(1)) + "0 /* _abnormal_termination() */"; });
    }
    // FILD reads a signed number of 64 bits, and the two halves put together are none until said so: Visual C++ 4 knows no way from an unsigned one. (PERFMON)
    static const Regex whole(R"(\((float(?:4|8|10))\)CONCAT44\()");
    if (has(")CONCAT44(")) text = whole.replace_all(text, [](const RegexMatch& m) { return std::format("({})(int8)CONCAT44(", m.group(1)); });
    return text;
}

// A structure's field that is called somewhere is declared as the address of a function, and C counts no bytes from one. Where the same place holds a table's
// address (`(**(code **)(p->f_1c + 0x5c))()`: WIN32K's EngStretchBlt) it is counted from as the number it is.
std::string with_code_fields_counted(std::string text, std::span<const std::string> structs) {
    if (text.find("->f_") == std::string::npos) return text;
    static const Regex counted(R"(([^\w)>.]|^)(\w+)->(f_[0-9a-f]+)( [+-] (?:0x[0-9a-f]+|\d+)))"), pointer(R"(\b(s_\w+|struct_\d+) \*(\w+)\s*[;,)])");
    std::map<std::string, std::string, std::less<>> of;   // a variable -> what it points to
    pointer.for_each_match(text, [&](const RegexMatch& m) { return of.emplace(m.group(2), m.group(1)), true; });
    if (of.empty()) return text;
    return counted.replace_all(text, [&](const RegexMatch& m) {
        const auto type = of.find(m.group(2));
        if (type == of.end()) return std::string(m.group(0));
        const std::string begins = "struct " + type->second + " {", field = " code * " + std::string(m.group(3)) + ";";
        const bool code = std::ranges::any_of(structs, [&](const std::string& s) { return s.starts_with(begins) && s.find(field) != std::string::npos; });
        return code ? std::format("{}(int4){}->{}{}", m.group(1), m.group(2), m.group(3), m.group(4)) : std::string(m.group(0));
    });
}

}  // namespace cb::decompile::c_text
