/* CbBuild.h: Core.dll's Bd functions: the tools that make programs from source: the C compilers (WinCompiler, CodeBreaker's
   own, for 16-bit and 32-bit x86 code; OpenWatcom's wcc and wcc386 are still there beside it), the linker and the assemblers
   (CodeBreaker's own; x86asm is NASM's, with a MASM mode).

   One call is one run of a tool, as its program would run given the same arguments, folder and variables: the same files
   written, the same messages, the same exit code. Any thread may call, and runs on different threads go on at the same time:
   each has its own state and its own folder (the process's working folder is never moved). A run that crashes ends with
   CB_STATUS_UNHANDLED_EXCEPTION; the process and later runs go on. The compilers and the linker are Windows only for now:
   elsewhere they return CB_STATUS_NOT_IMPLEMENTED. The assembler runs on every system. */
#ifndef CB_BUILD_H
#define CB_BUILD_H

#include "CbCore.h"

CB_EXTERN_C_BEGIN

typedef struct CbBuildInfo {
    uint32_t size;         /* the caller sets sizeof(CbBuildInfo) */
    uint32_t isAvailable;  /* 0: this system's kernel has no compilers and no linker */
    char compilers[72];    /* a hash of what the compilers are made of: an object is made again when it changes */
    char ownCompiler[72];  /* the same of WinCompiler's own (CB_COMPILER_OWN_16 and _32) */
    char ownLinker[72];    /* the same of CodeBreaker's own linker */
    char ownAssembler[72]; /* and of its assembler */
} CbBuildInfo;

#define CB_TOOL_OUTPUT ((uint32_t)1) /* what the program writes to its standard output */
#define CB_TOOL_ERRORS ((uint32_t)2) /* and to its error output */

/* Routines the kernel calls back before the function they were given to returns. They must not throw. */
typedef void(CB_CALL* CbToolTextRoutine)(void* context, uint32_t stream, const char* text, size_t size);

typedef struct CbToolVariable {
    const char* name;
    const char* value;
} CbToolVariable;

typedef struct CbToolFile {
    const char* name; /* UTF-8 */
    const void* bytes;
    size_t size;
} CbToolFile;

/* Gets a file the run wrote, by the name the run was given for it (or its full name). */
typedef void(CB_CALL* CbToolWriteRoutine)(void* context, const CbToolFile* file);

typedef struct CbToolRun {
    uint32_t size; /* the caller sets sizeof(CbToolRun) */
    uint32_t argumentCount;
    const char* const* arguments; /* what follows the program's name on its command line */
    const char* folder;           /* the folder its relative names are in (UTF-8) */
    const CbToolVariable* variables; /* environment variables for this run; the others are the process's */
    uint32_t variableCount;
    int32_t exitCode;       /* set when the call succeeds */
    CbToolTextRoutine text; /* gets each stream that is not empty, whole, once; when the call fails, why (CB_TOOL_ERRORS) */
    void* context;
    /* The compilers and the linker: files given in memory, read in place of the disk's (a relative name is in `folder`; the bytes
       stay good until the call returns), and, when `wrote` is not NULL, what gets the object a compile makes, which is then not
       written to the disk. The assembler has these in CbAssembly and looks at neither. */
    const CbToolFile* files;
    size_t fileCount;
    CbToolWriteRoutine wrote;
} CbToolRun;

/* A function's body given as calls instead of C text. The compiler asks the caller, function by function; a body is made of
   steps, in the order the C text would have them. An expression's operands come before its operator, except where the
   text has a word first (a cast, a call, `if`). A step takes and gives trees of the compiler's, good only until the body is
   finished. */
#define CB_COMPILER_I86 ((uint32_t)16)
#define CB_COMPILER_I386 ((uint32_t)32)
/* WinCompiler's own compiler, for 16-bit and for 32-bit code. It takes the switches of Microsoft's cl, finds <...> in the folders
   of the variable INCLUDE, and writes to the disk alone. `files` are headers and sources it reads from memory: no `wrote`, no bodies. */
#define CB_COMPILER_OWN_16 ((uint32_t)116)
#define CB_COMPILER_OWN_32 ((uint32_t)132)

/* `next`: what the text has after a statement: 0 another statement, 1 `else`, 2 the block's `}`, 3 a do's `while`. */
enum {
    CB_BODY_EXPRESSION_START = 1, /* a full expression begins */
    CB_BODY_NAME,                 /* text; detail: 1 when `(` follows */
    CB_BODY_INTEGER,              /* number; detail: 0 int, 1 unsigned, 2 long, 3 unsigned long, 4 long long, 5 unsigned long long */
    CB_BODY_BINARY,               /* left, right; detail: + - * / % << >> & | ^ == != < <= > >= as 0 to 15 */
    CB_BODY_UNARY,                /* left; detail: *x &x !x -x ~x +x ++x --x x++ x-- as 0 to 9 */
    CB_BODY_ASSIGN,               /* left, right; detail: = += -= *= /= %= <<= >>= &= |= ^= as 0 to 10 */
    CB_BODY_TYPE,                 /* text: a type as a cast writes it; gives a type (tree and modifiers) */
    CB_BODY_BASE_TYPE,            /* text: a type's words; gives 0 when it can only be read as text */
    CB_BODY_POINTER_TO,           /* left and modifiers: a type; gives a type */
    CB_BODY_CAST,                 /* left and modifiers: the type; right: the value */
    CB_BODY_MEMBER,               /* left; text: the field; detail: 1 for `->` */
    CB_BODY_INDEX,                /* left[right] */
    CB_BODY_COMMA,                /* left, right */
    CB_BODY_LOGICAL_LEFT,         /* left; detail: 1 for &&, 0 for ||; gives a tree and its flags */
    CB_BODY_LOGICAL,              /* left and flags: what CB_BODY_LOGICAL_LEFT gave; right */
    CB_BODY_CALL_START,           /* left: what is called; detail: 1 when it has arguments */
    CB_BODY_CALL_ARGUMENT,        /* left: every argument but the last */
    CB_BODY_CALL_END,             /* left: the last argument; gives the call */
    CB_BODY_STATEMENT,            /* a statement begins */
    CB_BODY_LABEL,                /* text */
    CB_BODY_EXPRESSION,           /* left; detail: next */
    CB_BODY_EMPTY,                /* detail: next */
    CB_BODY_RETURN_VALUE,         /* left; detail: next */
    CB_BODY_RETURN_VOID,          /* detail: next */
    CB_BODY_BREAK,                /* detail: next */
    CB_BODY_CONTINUE,             /* detail: next */
    CB_BODY_GOTO,                 /* text; detail: next */
    CB_BODY_OPEN,                 /* `{` */
    CB_BODY_CLOSE,                /* `}`; detail: next */
    CB_BODY_IF,                   /* left: the condition */
    CB_BODY_WHILE,                /* before its condition is made */
    CB_BODY_WHILE_CONDITION,      /* left */
    CB_BODY_DO,
    CB_BODY_DO_WHILE,             /* left; detail: next */
    CB_BODY_FOR,
    CB_BODY_FOR_START,            /* left, or NULL */
    CB_BODY_FOR_LOOP,             /* the first `;` */
    CB_BODY_FOR_CONDITION,        /* left, or NULL */
    CB_BODY_FOR_STEP,             /* left, or NULL */
    CB_BODY_SWITCH,               /* left */
    CB_BODY_CASE,                 /* number (signed) */
    CB_BODY_DEFAULT,
    CB_BODY_HAS_FAILED            /* gives 1 when a step was refused: the object is not to be used */
};

typedef struct CbBodyStep {
    uint32_t operation; /* CB_BODY_* */
    uint32_t detail;
    void* left;
    void* right;
    uint32_t modifiers;
    uint32_t flags;
    uint64_t number;
    const char* text;
    size_t textSize;
} CbBodyStep;

typedef struct CbBodyTree {
    void* tree;
    uint32_t modifiers; /* of a type */
    uint32_t flags;     /* of CB_BODY_LOGICAL_LEFT */
} CbBodyTree;

/* One token of a macro's text: its spelling, or, when `parameter` is not -1, the argument that goes there. */
typedef void(CB_CALL* CbMacroTokenRoutine)(void* context, const char* text, size_t size, int32_t parameter);

typedef struct CbBodyBuilder {
    void* builder; /* the first argument of its functions */
    uint32_t(CB_CALL* step)(void* builder, const CbBodyStep* step, CbBodyTree* tree);
    /* The macro of that name, token by token; 0 when there is none a caller can expand. `parameterCount`: -1 when it takes no `()`. */
    uint32_t(CB_CALL* macro)(void* builder, const char* name, size_t size, int32_t* parameterCount, CbMacroTokenRoutine token,
                             void* context);
    /* Why a step was refused (CB_TOOL_ERRORS). */
    void(CB_CALL* why)(void* builder, CbToolTextRoutine text, void* context);
} CbBodyBuilder;

typedef struct CbBodySource {
    uint32_t size; /* the caller sets sizeof(CbBodySource) */
    uint32_t reserved;
    void* context;
    /* Does the caller give this function's body? 0: the text's is compiled. */
    uint32_t(CB_CALL* gives)(void* context, const char* function, size_t size);
    void(CB_CALL* build)(void* context, const char* function, size_t size, const CbBodyBuilder* builder);
} CbBodySource;

CB_API CbStatus CB_CALL BdQueryTools(CbBuildInfo* info);
/* One compile. `compiler`: CB_COMPILER_*; `bodies`: NULL, or the bodies the caller gives. CB_STATUS_SUCCESS when the compiler
   ran, whatever it made of the source: `exitCode` says that. */
CB_API CbStatus CB_CALL BdCompileSource(uint32_t compiler, CbToolRun* run, const CbBodySource* bodies);
/* One link. */
CB_API CbStatus CB_CALL BdLinkProgram(CbToolRun* run);

/* WinCompiler's own LINK, LIB, IMPLIB and RC, called as makefiles call Microsoft's: their arguments and exit codes, for 16-bit and for 32-bit
   programs. The linker reads the variables LINK and LIB, the resource compiler INCLUDE. Files are read and written on the disk alone: no `files`, no `wrote`. */
#define CB_LINKER_OWN_16 ((uint32_t)16)
#define CB_LINKER_OWN_32 ((uint32_t)32)
#define CB_LIBRARIAN_OWN_16 ((uint32_t)116)
#define CB_LIBRARIAN_OWN_32 ((uint32_t)132)
#define CB_IMPORT_LIBRARIAN_OWN_16 ((uint32_t)316)
#define CB_RESOURCE_COMPILER_OWN_16 ((uint32_t)216)
#define CB_RESOURCE_COMPILER_OWN_32 ((uint32_t)232)
/* WinCompiler's own assembler, for MASM 6's language, called as makefiles call Microsoft's ML (/c /Fo ...), or as our module builds call one (-q -fo=...): then
   the exit code is the number of errors. It takes `files` and `wrote`. */
#define CB_ASSEMBLER_X86 ((uint32_t)86)
/* One run of the tool CB_LINKER_OWN_*, CB_LIBRARIAN_OWN_*, CB_IMPORT_LIBRARIAN_OWN_16, CB_RESOURCE_COMPILER_OWN_* or CB_ASSEMBLER_X86. */
CB_API CbStatus CB_CALL BdRunOwnTool(uint32_t tool, CbToolRun* run);

/* The assembler reads and writes no file itself: a run is wholly in memory. */
/* Gives a file the run asks for that is not among `files` (an include), by its full name: 1 and its bytes, which stay good until
   the next call or the end of the run, or 0 when there is none. */
typedef uint32_t(CB_CALL* CbToolReadRoutine)(void* context, const char* name, CbToolFile* file);

typedef struct CbAssembly {
    uint32_t size;    /* the caller sets sizeof(CbAssembly) */
    uint32_t hasCrLf; /* 1: the text it writes (listing, map, messages) has CR LF line ends */
    const CbToolFile* files; /* by full path; a relative name is in the run's folder */
    size_t fileCount;
    CbToolReadRoutine read; /* or NULL */
    CbToolWriteRoutine write;
    void* context;
} CbAssembly;

/* One run of the assembler. Its arguments are NASM's; it looks at no variables. */
CB_API CbStatus CB_CALL BdAssembleSource(CbToolRun* run, const CbAssembly* assembly);

CB_EXTERN_C_END

#endif /* CB_BUILD_H */
