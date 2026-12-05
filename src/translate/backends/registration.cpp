// translate/backends/registration.cpp -- every back end registers itself with the hub: the language it writes, the module that writes it, and a rule
// set for each source language it writes, with the proof of that pair. The file-level rule sets are the ones translate_file.hpp runs; the others are
// the routes the plan's survey lists (docs: work/unify/LANGUAGE_PLAN.md, section 1) and are judged by their own commands.
#include "translate/registry.hpp"

namespace cb::translate::registry {

// Java as C11 on the C runtime (backends/c_java).
void register_c_back_end(Registry& r) {
    r.add(BackEnd{"c",
                  "backends/c_java",
                  {{"java", "translate_file", "builds the C translation, runs it beside the Java program (javac and the JVM), and compares what they print and their exit code",
                    {"jdk", "cc"}, true}}});
    r.add(BackEnd{"c",
                  "backends/c_java with rules/csharp_java",
                  {{"csharp", "translate_file", "builds the C translation of the C# program, runs it beside the original (csc and the installed .NET), and compares what they print and their exit code",
                    {"dotnet", "cc"}, true},
                   {"python", "translate_file", "builds the C translation of the Python module (rule set python), runs it beside CPython, and compares the answer of every run_* function",
                    {"python", "cc"}, true}}});
}

// The C++03 back end writes a Java conversion's bodies; C# reaches it through the Java declaration skeleton (dotnet/cs2cpp).
void register_cpp03_back_end(Registry& r) {
    r.add(BackEnd{"cpp03",
                  "backends/cpp03",
                  {{"java", "javajudge", "Alpha and Beta classes judged alike, one by one, the Alpha 360 build warning-free", {"jdk", "cxx"}, false}}});
    r.add(BackEnd{"cpp03",
                  "dotnet/cs2cpp with backends/cpp03",
                  {{"csharp", "cb_tests translate.cs2cpp", "its unit tests build the Shapes program and compare it with C#; the rest is refused (no command runs this route: judge-cs-cpp proves backends/csharp_cpp17)", {"dotnet", "cxx"}, false}}});
    r.add(BackEnd{"cpp17",
                  "backends/cpp03_cpp17 (Bodies17)",
                  {{"java", "javajudge", "the transpiler's Cpp17 dialect judged on the Alpha classes", {"jdk", "cxx"}, false}}});
}

// The L2 core library's C++17 writer: one emitter, a rule set per source language.
void register_cpp17_back_end(Registry& r) {
    r.add(BackEnd{"cpp17",
                  "l2 core cpp17",
                  {{"java", "translate_file", "builds the C++17 translation, runs it beside the Java program (javac and the JVM), and compares what they print and their exit code",
                    {"jdk", "cxx", "l2"}, true},
                   {"python", "judge-py-cpp",
                    "builds the C++17 translation, runs it beside the Python module (CPython), and compares the answer of every run_* function",
                    {"python", "cxx", "l2"}, true}}});
}

// C# as C# (and Java as C#): the one C# back end, ILSpy's syntax tree and output visitor over L2 (dotnet/decompiler/csharp/l2_syntax_builder),
// with the rule set java (translate/rules/java_csharp) for Java's library.
void register_csharp_back_end(Registry& r) {
    r.add(BackEnd{"csharp",
                  "dotnet/decompiler/csharp/l2_syntax_builder",
                  {{"csharp", "judge-cs-cpp", "writes the program as C# again, runs both (csc and the installed .NET), and compares what they print and their exit code",
                    {"dotnet"}, true},
                   {"c", "translate_file", "writes the C program as C# (rule set c: the pointer-free subset), runs both (clang, csc and the installed .NET), and compares what they print and their exit code",
                    {"dotnet", "cc"}, true},
                   {"java", "translate_file", "writes the program as C#, runs it beside the Java program (javac and the JVM), and compares what they print and their exit code",
                    {"jdk", "dotnet"}, true}}});
}

// C# as C++17 on its own runtime (csrt.hpp): the emitter the plan folds into the L2 core's C++17 writer.
void register_csharp_cpp17_back_end(Registry& r) {
    r.add(BackEnd{"cpp17",
                  "backends/csharp_cpp17",
                  {{"csharp", "judge-cs-cpp",
                    "builds the C++17 translation, runs it beside the C# program (csc and the installed .NET), and compares what they print and their exit code",
                    {"dotnet", "cxx"}, true}}});
}

// C (and C++, through the same clang front end) as Java 17; and the Java emitter for class-shaped L2 (backends/java_l2), whose rule sets restate another
// managed language as Java's (translate/rules/csharp_java).
void register_java_back_end(Registry& r) {
    r.add(BackEnd{"java",
                  "backends/java",
                  {{"c", "judge-c-java", "each corpus program run as C and as Java: 184 of 187 C programs equivalent; the C++ programs 7 of 9, two refused", {"cxx", "jdk"}, true}}});
    r.add(BackEnd{"java",
                  "backends/java_l2 with rules/csharp_java",
                  {{"csharp", "translate_file", "writes the program as Java, runs it beside the C# program (csc and the installed .NET, javac and the JVM), and compares what they print and their exit code",
                    {"dotnet", "jdk"}, true},
                   {"python", "translate_file", "writes the Python module as Java (rule set python), runs it beside CPython, and compares the answer of every run_* function",
                    {"python", "jdk"}, true}}});
}

// Rust: one emitter (backends/rust_emit), a rule set per source language: Java on the runtime jrt.rs (backends/rust_java), C on crt.rs (backends/rust_c).
void register_rust_back_end(Registry& r) {
    r.add(BackEnd{"rust",
                  "backends/rust",
                  {{"java", "translate_file", "writes the program as Rust, runs it beside the Java program (javac and the JVM, rustc), and compares what they print and their exit code",
                    {"jdk", "rustc"}, true},
                   {"c", "translate_file", "writes the C program as Rust (unsafe, over raw pointers), builds it with rustc without a warning, runs it beside the program built by clang, and compares what they print and their exit code",
                    {"clang", "rustc"}, true},
                   {"csharp", "translate_file", "writes the C# program as Rust (rule set csharp, Java-shaped L2 on the Rust back end for Java), runs it beside the C# program (csc and the installed .NET), and compares what they print and their exit code",
                    {"dotnet", "rustc"}, true}}});
}

// Go: one emitter (backends/go_emit), a rule set per source language: Java on the runtime jrt (backends/go_java), C on crt (backends/go_c).
void register_go_back_end(Registry& r) {
    r.add(BackEnd{"go",
                  "backends/go",
                  {{"java", "translate_file", "writes the program as Go, runs it beside the Java program (javac and the JVM, go build), and compares what they print and their exit code",
                    {"jdk", "go"}, true},
                   {"c", "translate_file", "writes the C program as Go, builds it with go, runs it beside the program built by clang, and compares what they print and their exit code",
                    {"clang", "go"}, true},
                   {"csharp", "translate_file", "writes the C# program as Go (rule set csharp, Java-shaped L2 on the Go back end for Java), runs it beside the C# program (csc and the installed .NET), and compares what they print and their exit code",
                    {"dotnet", "go"}, true}}});
}

// Java, C# and C as Object Pascal (Free Pascal, Delphi mode): the emitter for class-shaped L2 (backends/pascal_l2), whose rule sets are the library and type mappings of
// the source language (C through rules/c_csharp). The proof is `translate conform`: written, built with fpc and run beside the reference; not a file-level path yet.
void register_pascal_back_end(Registry& r) {
    r.add(BackEnd{"pascal",
                  "backends/pascal_l2",
                  {{"java", "translate conform", "writes the program as Pascal, builds it with Free Pascal (fpc -Mdelphi) and compares what it prints with the reference", {"fpc"}, false},
                   {"csharp", "translate conform", "writes the program as Pascal, builds it with Free Pascal (fpc -Mdelphi) and compares what it prints with the reference", {"fpc"}, false},
                   {"c", "translate conform", "writes the pointer-free C program as Pascal (through the rule set c), builds it with Free Pascal and compares what it prints with the reference",
                    {"fpc"}, false}}});
}

// Java, C# and C as VB.NET (backends/vbnet_l2): the same .NET, so a C# program's library is written as it is; the rule sets are the Java library's mapping and, for C, rules/c_csharp.
// Built with the SDK's vbc (the way the C# programs are with csc) and run on the installed runtime; the proof is `translate conform`.
void register_vbnet_back_end(Registry& r) {
    r.add(BackEnd{"vbnet",
                  "backends/vbnet_l2",
                  {{"csharp", "translate conform", "writes the program as VB.NET, builds it with the SDK's vbc and compares what it prints with the reference", {"dotnet"}, false},
                   {"java", "translate conform", "writes the program as VB.NET, builds it with the SDK's vbc and compares what it prints with the reference", {"dotnet"}, false},
                   {"c", "translate conform", "writes the pointer-free C program as VB.NET (through the rule set c), builds it with the SDK's vbc and compares what it prints with the reference",
                    {"dotnet"}, false}}});
}

// C (through rules/c_csharp) and C# as Visual Basic 6 (backends/vb6_l2): the procedural subset VB6 has a form for. Built with VB6.EXE where it is installed; the proof is `translate
// conform --backends vb6` there, and golden text and the refusals' reasons elsewhere.
void register_vb6_back_end(Registry& r) {
    r.add(BackEnd{"vb6",
                  "backends/vb6_l2",
                  {{"csharp", "translate conform", "writes the program as VB6, builds it with VB6.EXE and compares what it prints with the reference", {"vb6"}, false},
                   {"c", "translate conform", "writes the pointer-free C program as VB6 (through the rule set c), builds it with VB6.EXE and compares what it prints with the reference", {"vb6"}, false}}});
}

// C# and C (through rules/c_csharp) as F# (backends/fsharp_l2): the same .NET, so a C# program's library is written as it is. Built with the SDK's own fsc.dll and run on the
// installed runtime; the proof is `translate conform`.
void register_fsharp_back_end(Registry& r) {
    r.add(BackEnd{"fsharp",
                  "backends/fsharp_l2",
                  {{"csharp", "translate conform", "writes the program as F#, builds it with the SDK's fsc and compares what it prints with the reference", {"dotnet"}, false},
                   {"c", "translate conform", "writes the pointer-free C program as F# (through the rule set c), builds it with the SDK's fsc and compares what it prints with the reference",
                    {"dotnet"}, false}}});
}

// Java and C# (through rules/csharp_java) as Kotlin (backends/kotlin_l2): the same JVM and library as Java. Built with kotlinc (toolchains/kotlin, CB_KOTLINC or the PATH).
void register_kotlin_back_end(Registry& r) {
    r.add(BackEnd{"kotlin",
                  "backends/kotlin_l2",
                  {{"java", "translate conform", "writes the program as Kotlin, builds it with kotlinc and compares what it prints with the reference", {"jdk", "kotlinc"}, false},
                   {"csharp", "translate conform", "writes the program as Kotlin (through the rule set csharp), builds it with kotlinc and compares what it prints with the reference", {"dotnet", "kotlinc"}, false}}});
}

// Java and C# (through rules/csharp_java) as Scala 3 (backends/scala_l2): the same JVM and library as Java. Built with scalac (toolchains/scala, CB_SCALAC or the PATH).
void register_scala_back_end(Registry& r) {
    r.add(BackEnd{"scala",
                  "backends/scala_l2",
                  {{"java", "translate conform", "writes the program as Scala, builds it with scalac and compares what it prints with the reference", {"jdk", "scalac"}, false},
                   {"csharp", "translate conform", "writes the program as Scala (through the rule set csharp), builds it with scalac and compares what it prints with the reference", {"dotnet", "scalac"}, false}}});
}

// Java, C# and C as Objective-C (backends/objc_l2) and as Swift (backends/swift_l2). Objective-C is built with clang against a stand-in for Foundation and GNUstep's libobjc2 (the
// project's toolchains/msys2) and run; Swift is built with swiftc (toolchains/swift) under Visual Studio's linker and run. The proof is `translate conform`.
void register_objc_back_end(Registry& r) {
    r.add(BackEnd{"objc",
                  "backends/objc_l2",
                  {{"csharp", "translate conform", "writes the program as Objective-C, builds it with clang against libobjc2 and compares what it prints with the reference (type-checks only where libobjc2 is absent)", {"clang"}, false},
                   {"java", "translate conform", "writes the program as Objective-C, builds it with clang against libobjc2 and compares what it prints with the reference (type-checks only where libobjc2 is absent)", {"clang"}, false},
                   {"c", "translate conform", "writes the pointer-free C program as Objective-C (through the rule set c), builds it with clang against libobjc2 and compares what it prints with the reference", {"clang"}, false}}});
}

void register_swift_back_end(Registry& r) {
    r.add(BackEnd{"swift",
                  "backends/swift_l2",
                  {{"csharp", "translate conform", "writes the program as Swift, builds it with swiftc and compares what it prints with the reference", {"swiftc"}, false},
                   {"java", "translate conform", "writes the program as Swift, builds it with swiftc and compares what it prints with the reference", {"swiftc"}, false},
                   {"c", "translate conform", "writes the pointer-free C program as Swift (through the rule set c), builds it with swiftc and compares what it prints with the reference", {"swiftc"}, false}}});
}

// D (backends/d_l2: classes, interfaces, structs) and Fortran, Ada and Zig (backends/proc_l2: the static, pointer-free part) from Java, C# and C (docs/design/languages.md
// part 4.7). Each is built with its compiler from the project's toolchains folder and run; the proof is `translate conform`.

void register_d_back_end(Registry& r) {
    r.add(BackEnd{"d",
                  "backends/d_l2",
                  {{"csharp", "translate conform", "writes the program as D, builds it with LDC (ldc2) and compares what it prints with the reference", {"ldc2"}, false},
                   {"java", "translate conform", "writes the program as D, builds it with LDC (ldc2) and compares what it prints with the reference", {"ldc2"}, false},
                   {"c", "translate conform", "writes the pointer-free C program as D (through the rule set c), builds it with LDC (ldc2) and compares what it prints with the reference", {"ldc2"}, false}}});
}

void register_fortran_back_end(Registry& r) {
    r.add(BackEnd{"fortran",
                  "backends/proc_l2",
                  {{"csharp", "translate conform", "writes the program as Fortran, builds it with gfortran and compares what it prints with the reference", {"gfortran"}, false},
                   {"java", "translate conform", "writes the program as Fortran, builds it with gfortran and compares what it prints with the reference", {"gfortran"}, false},
                   {"c", "translate conform", "writes the pointer-free C program as Fortran (through the rule set c), builds it with gfortran and compares what it prints with the reference", {"gfortran"}, false}}});
}

void register_ada_back_end(Registry& r) {
    r.add(BackEnd{"ada",
                  "backends/proc_l2",
                  {{"csharp", "translate conform", "writes the program as Ada, builds it with GNAT (gnatmake) and compares what it prints with the reference", {"gnatmake"}, false},
                   {"java", "translate conform", "writes the program as Ada, builds it with GNAT (gnatmake) and compares what it prints with the reference", {"gnatmake"}, false},
                   {"c", "translate conform", "writes the pointer-free C program as Ada (through the rule set c), builds it with GNAT (gnatmake) and compares what it prints with the reference", {"gnatmake"}, false}}});
}

void register_zig_back_end(Registry& r) {
    r.add(BackEnd{"zig",
                  "backends/proc_l2",
                  {{"csharp", "translate conform", "writes the program as Zig, builds it with Zig and compares what it prints with the reference", {"zig"}, false},
                   {"java", "translate conform", "writes the program as Zig, builds it with Zig and compares what it prints with the reference", {"zig"}, false},
                   {"c", "translate conform", "writes the pointer-free C program as Zig (through the rule set c), builds it with Zig and compares what it prints with the reference", {"zig"}, false}}});
}

}  // namespace cb::translate::registry
