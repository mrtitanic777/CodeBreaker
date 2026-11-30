// cb-unity: alone
// translate/backends/proc_l2.cpp -- see proc_l2.hpp.
#include "translate/backends/proc_l2.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <map>
#include <set>

#include "core/fs.hpp"
#include "core/text.hpp"
#include "translate/backends/toolfind.hpp"

namespace cb::translate::backends::proc_l2 {

namespace {

struct Ex {
    std::string code;
    bool atom = true;
    std::string at() const { return atom ? code : "(" + code + ")"; }
};

[[noreturn]] void decline(const std::string& why) { throw Decline(why); }
const ir::ClassType* class_type_of(const ir::TypeP& t) { return t ? std::get_if<ir::ClassType>(&t->body) : nullptr; }
const ir::PrimType* prim_of(const ir::TypeP& t) { return t ? std::get_if<ir::PrimType>(&t->body) : nullptr; }
bool is_string(const ir::TypeP& t) {
    const auto* c = class_type_of(t);
    return c != nullptr && (c->name == "System.String" || c->name == "java.lang.String");
}
bool is_void(const ir::TypeP& t) { return !t || std::holds_alternative<ir::VoidType>(t->body); }
bool has_mod(const std::vector<std::string>& mods, const char* m) { return std::find(mods.begin(), mods.end(), m) != mods.end(); }
int bits_of(ir::Prim p) {
    switch (p) {
        case ir::Prim::I8: case ir::Prim::U8: return 8;
        case ir::Prim::I16: case ir::Prim::U16: return 16;
        case ir::Prim::I32: case ir::Prim::U32: return 32;
        case ir::Prim::I64: case ir::Prim::U64: return 64;
        default: return 0;
    }
}
bool is_char_type(const ir::TypeP& t, const std::string& lang) {   // a Java or C# `char`: a 16-bit code unit
    const auto* p = prim_of(t);
    return p != nullptr && p->prim == ir::Prim::U16 && (p->encoding || lang == "java");
}
bool is_unsigned(ir::Prim p) { return p == ir::Prim::U8 || p == ir::Prim::U16 || p == ir::Prim::U32 || p == ir::Prim::U64; }

class Emitter {
public:
    Emitter(std::span<ir::Node* const> units, Dialect d) : units_(units), d_(d) {}

    std::vector<File> run() {
        collect();
        std::string code;
        for (const ir::MethodDecl* m : methods_) code += procedure(*m, false);
        const std::string classes = class_code();
        std::string specs;
        if (d_ == Dialect::Ada)
            for (const std::string& sg : specs_) specs += "    " + sg + ";\n";
        std::string globals;
        for (const ir::FieldDecl* f : fields_) globals += global_decl(*f);
        for (const std::string& q : class_order_)
            if (classes_.at(q).enumeration) globals += enum_globals(classes_.at(q));
        const bool coded = main_ != nullptr && !is_void(main_->ret);
        switch (d_) {
            case Dialect::Fortran: {
                for (const std::string& r : fort_refs_) {   // (an array of objects is an array of a record that holds the pointer)
                    const std::string end = "    end type Obj_" + r + "\n";
                    const std::size_t at = class_types_.find(end);
                    if (at != std::string::npos) class_types_.insert(at + end.size(), "    type :: Ref_Obj_" + r + "\n        type(Obj_" + r + "), pointer :: p => null()\n    end type Ref_Obj_" + r + "\n");
                }
                std::string t = "! written by CodeBreaker's Fortran back end\nprogram app\n    implicit none\n" + class_types_ + globals + "contains\n" + classes + code +
                                "    function cb_i(n) result(s)\n        integer(8), value :: n\n        character(len=:), allocatable :: s\n        character(len=24) :: b\n"
                                "        write(b, '(I0)') n\n        s = trim(b)\n    end function cb_i\n" + (fort_float_text_ ? fortran_float_text() : std::string()) + (fort_d2_ ? fortran_d2_text() : std::string()) + (strhash_ ? "    function cb_strhash(s) result(h)\n        character(len=*), intent(in) :: s\n        integer(4) :: h, i\n        h = 0\n        do i = 1, len(s)\n            h = 31_4 * h + ichar(s(i:i))\n        end do\n    end function cb_strhash\n" : std::string()) + "end program app\n";
                // the program's executable part sits before `contains`
                const std::string call = coded ? "    call exit(cb_main())\n" : "    call cb_main()\n";
                t.replace(t.find("contains\n"), 9, call + "contains\n");
                return {{"app.f90", t}};
            }
            case Dialect::Ada: {
                std::string array_types;
                for (const std::string& e : ada_arrays_) array_types += "    type Arr_" + e + " is array (Natural range <>) of " + e + ";\n    type Ref_" + e + " is access Arr_" + e + ";\n";
                std::string t = "--  written by CodeBreaker's Ada back end\nwith Ada.Text_IO;\nwith Ada.Command_Line;\nwith Ada.Strings.Unbounded;\nuse Ada.Strings.Unbounded;\n\nprocedure App is\n" + class_types_ + array_types + globals +
                                "    function Img (X : Long_Long_Integer) return String is\n        S : constant String := Long_Long_Integer'Image (X);\n    begin\n"
                                "        if S (S'First) = ' ' then\n            return S (S'First + 1 .. S'Last);\n        end if;\n        return S;\n    end Img;\n" + (ada_float_ ? ada_float_text() : std::string()) +
                                (strhash_ ? "    function Cb_Strhash (S : Unbounded_String) return Integer is \n        H : Integer := 0;\n        T : constant String := To_String (S);\n    begin\n        for C of T loop\n            H := 31 * H + Character'Pos (C);\n        end loop;\n        return H;\n    end Cb_Strhash;\n" : std::string()) +
                                specs + classes + code + "begin\n" +
                                (coded ? "    Ada.Command_Line.Set_Exit_Status (Ada.Command_Line.Exit_Status (Cb_Main));\n" : "    Cb_Main;\n") + "end App;\n";
                return {{"app.adb", t}};
            }
            case Dialect::Zig: {
                std::string t = "// written by CodeBreaker's Zig back end\nconst std = @import(\"std\");\n\n" + (zig_div_ ? zig_div_text() : std::string()) + (zig_float_text_ ? zig_float_helpers() : std::string()) + (zig_d2_ ? zig_d2_text() : std::string()) + (strhash_ ? "fn cb_strhash(s: []const u8) i32 {\n    var h: i32 = 0;\n    for (s) |c| h = 31 *% h +% @as(i32, c);\n    return h;\n}\n\n" : std::string()) + globals + (globals.empty() ? "" : "\n") + classes + code +
                                "pub fn main() void {\n" +
                                (coded ? "    const code = cb_main();\n    std.process.exit(@as(u8, @truncate(@as(u32, @bitCast(code)))));\n" : "    cb_main();\n") + "}\n";
                return {{"app.zig", t}};
            }
        }
        return {};
    }

private:
    std::span<ir::Node* const> units_;
    Dialect d_;
    std::string lang_ = "c";
    std::vector<const ir::MethodDecl*> methods_;
    std::vector<const ir::FieldDecl*> fields_;
    const ir::MethodDecl* main_ = nullptr;
    std::set<std::string> taken_;           // lower case names of the program's functions and variables
    std::string where_;
    // the function being written
    std::string out_;
    int depth_ = 1;
    std::map<std::string, std::string> names_;
    std::set<std::string> used_;
    std::vector<std::string> decls_;
    std::set<std::string> mutated_;
    std::set<std::string> ignored_;
    std::vector<std::pair<bool, bool>> loops_;   // (is a switch, a continue is allowed)
    std::string result_;
    ir::TypeP ret_;
    bool dummy_ = false;
    bool zig_div_ = false;
    mutable std::set<std::string> fort_refs_;   // Fortran: the hierarchies (by root) that arrays of objects were made of: each has a record holding the pointer
    bool fort_float_text_ = false, fort_d2_ = false;
    mutable std::set<std::string> ada_arrays_;   // Ada: the element types that arrays were made of (each has an array type and an access type)
    int blocks_ = 0;
    static bool is_array(const ir::TypeP& t) { return t && std::holds_alternative<ir::ArrayType>(t->body); }
    // Fortran writes the shape after the name
    std::string vn(const ir::TypeP& t, const std::string& n) const { return fortran() && is_array(t) ? n + "(:)" : n; }
    std::vector<std::string> specs_;       // Ada: each subprogram's specification, as its body has it

    // an argument as the parameter's type (an int given to a double parameter is converted: Ada and Fortran would not)
    Ex arg_value(ir::Node* a, const ir::SymP& sym, std::size_t i) {
        const Ex x = expr(a);
        if (zig() && sym && i < sym->refs.size() && sym->refs[i] != ir::PassMode::ByValue) return {"&" + x.at(), true};
        if (sym && i < sym->params.size() && sym->params[i] && a->type && is_float(sym->params[i])) return coerce(x, a->type, sym->params[i]);
        return x;
    }
    bool floats_ok() const { return (zig() || ada() || fortran()) && lang_ == "java"; }   // (Java's Double.toString is the one layout written so far)
    static bool is_float(const ir::TypeP& t) {
        const auto* p = prim_of(t);
        return p != nullptr && (p->prim == ir::Prim::F32 || p->prim == ir::Prim::F64);
    }
    bool hoist_ok_ = false;   // an increment inside the assignment being written may be done before it
    bool zig_float_text_ = false, zig_d2_ = false, strhash_ = false;
    mutable bool ada_float_ = false;
    static std::string ada_float_text() {
        return R"CBA(    package LF_IO is new Ada.Text_IO.Float_IO (Long_Float);
    function Cb_Jfloat (V : Long_Float; Fl : Boolean) return String is
        S : String (1 .. 40);
        D : String (1 .. 24);
        N : Natural := 0;
        P : Positive := 1;
        Q : Positive;
        E10 : Integer;
        Neg : constant Boolean := V < 0.0;
        R : Unbounded_String;
    begin
        if V /= V then
            return "NaN";
        end if;
        if V > Long_Float'Last then
            return "Infinity";
        end if;
        if V < -Long_Float'Last then
            return "-Infinity";
        end if;
        if V = 0.0 then
            return "0.0";
        end if;
        loop
            LF_IO.Put (S, V, Aft => P, Exp => 2);
            exit when P = 16 or else (if Fl then Float (Long_Float'Value (S)) = Float (V) else Long_Float'Value (S) = V);
            P := P + 1;
        end loop;
        Q := 1;
        while S (Q) = ' ' or else S (Q) = '-' loop
            Q := Q + 1;
        end loop;
        while S (Q) /= 'E' loop
            if S (Q) /= '.' then
                N := N + 1;
                D (N) := S (Q);
            end if;
            Q := Q + 1;
        end loop;
        E10 := Integer'Value (S (Q + 1 .. 40));
        while N > 1 and then D (N) = '0' loop
            N := N - 1;
        end loop;
        if Neg then
            Append (R, '-');
        end if;
        if E10 >= -3 and then E10 < 7 then
            if E10 >= 0 then
                for K in 1 .. E10 + 1 loop
                    if K <= N then
                        Append (R, D (K));
                    else
                        Append (R, '0');
                    end if;
                end loop;
                Append (R, '.');
                if N > E10 + 1 then
                    Append (R, D (E10 + 2 .. N));
                else
                    Append (R, '0');
                end if;
            else
                Append (R, "0.");
                for K in 1 .. -E10 - 1 loop
                    Append (R, '0');
                end loop;
                Append (R, D (1 .. N));
            end if;
        else
            Append (R, D (1));
            Append (R, '.');
            if N > 1 then
                Append (R, D (2 .. N));
            else
                Append (R, '0');
            end if;
            Append (R, 'E');
            Append (R, Img (Long_Long_Integer (E10)));
        end if;
        return To_String (R);
    end Cb_Jfloat;
    function Cb_D2I (X : Long_Float) return Integer is
    begin
        if X /= X then
            return 0;
        end if;
        if X >= 2147483647.0 then
            return 2147483647;
        end if;
        if X <= -2147483648.0 then
            return -2147483647 - 1;
        end if;
        return Integer (Long_Float'Truncation (X));
    end Cb_D2I;
    function Cb_D2L (X : Long_Float) return Long_Long_Integer is
    begin
        if X /= X then
            return 0;
        end if;
        if X >= 9.223372036854775807E18 then
            return Long_Long_Integer'Last;
        end if;
        if X <= -9.223372036854775808E18 then
            return Long_Long_Integer'First;
        end if;
        return Long_Long_Integer (Long_Float'Truncation (X));
    end Cb_D2L;
)CBA";
    }
    static std::string zig_float_helpers() {
        return R"CBZ(// Double.toString and Float.toString of Java: the shortest digits that read back, in Java's layout
fn cb_jfloat(cb_v: anytype) []const u8 {
    const cb_a = std.heap.page_allocator;
    if (cb_v != cb_v) return "NaN";
    if (cb_v == std.math.inf(@TypeOf(cb_v))) return "Infinity";
    if (cb_v == -std.math.inf(@TypeOf(cb_v))) return "-Infinity";
    if (cb_v == 0) return if (std.math.signbit(cb_v)) "-0.0" else "0.0";
    const cb_sci = std.fmt.allocPrint(cb_a, "{e}", .{@abs(cb_v)}) catch unreachable;
    const cb_at = std.mem.indexOfScalar(u8, cb_sci, 'e').?;
    const cb_e10 = std.fmt.parseInt(i32, cb_sci[cb_at + 1 ..], 10) catch unreachable;
    var cb_digits: [32]u8 = undefined;
    var cb_n: usize = 0;
    for (cb_sci[0..cb_at]) |cb_ch| {
        if (cb_ch != '.') {
            cb_digits[cb_n] = cb_ch;
            cb_n += 1;
        }
    }
    var cb_out = std.ArrayList(u8).empty;
    if (cb_v < 0) cb_out.append(cb_a, '-') catch unreachable;
    if (cb_e10 >= -3 and cb_e10 < 7) {
        if (cb_e10 >= 0) {
            const cb_ip: usize = @intCast(cb_e10 + 1);
            var cb_k: usize = 0;
            while (cb_k < cb_ip) : (cb_k += 1) cb_out.append(cb_a, if (cb_k < cb_n) cb_digits[cb_k] else '0') catch unreachable;
            cb_out.append(cb_a, '.') catch unreachable;
            if (cb_n > cb_ip) {
                cb_out.appendSlice(cb_a, cb_digits[cb_ip..cb_n]) catch unreachable;
            } else {
                cb_out.append(cb_a, '0') catch unreachable;
            }
        } else {
            cb_out.appendSlice(cb_a, "0.") catch unreachable;
            var cb_z: i32 = -cb_e10 - 1;
            while (cb_z > 0) : (cb_z -= 1) cb_out.append(cb_a, '0') catch unreachable;
            cb_out.appendSlice(cb_a, cb_digits[0..cb_n]) catch unreachable;
        }
    } else {
        cb_out.append(cb_a, cb_digits[0]) catch unreachable;
        cb_out.append(cb_a, '.') catch unreachable;
        if (cb_n > 1) {
            cb_out.appendSlice(cb_a, cb_digits[1..cb_n]) catch unreachable;
        } else {
            cb_out.append(cb_a, '0') catch unreachable;
        }
        cb_out.append(cb_a, 'E') catch unreachable;
        cb_out.appendSlice(cb_a, std.fmt.allocPrint(cb_a, "{d}", .{cb_e10}) catch unreachable) catch unreachable;
    }
    return cb_out.items;
}

)CBZ";
    }
    static std::string fortran_float_text() {
        return R"CBF(
    function cb_jfloat(v, fl) result(s)
        real(8), value :: v
        logical, value :: fl
        character(len=:), allocatable :: s
        character(len=64) :: b, f
        character(len=24) :: d
        integer :: n, p, q, e10, k
        real(8) :: w8
        real(4) :: w4
        s = ''
        if (v /= v) then
            s = 'NaN'
            return
        end if
        if (v > huge(v)) then
            s = 'Infinity'
            return
        end if
        if (v < -huge(v)) then
            s = '-Infinity'
            return
        end if
        if (v == 0.0_8) then
            if (sign(1.0_8, v) < 0.0_8) then
                s = '-0.0'
            else
                s = '0.0'
            end if
            return
        end if
        p = 1
        do
            write(f, '(A,I0,A)') '(ES40.', p - 1, 'E3)'
            write(b, f) v
            if (p == 17) exit
            if (fl) then
                read(b, *) w4
                if (w4 == real(v, 4)) exit
            else
                read(b, *) w8
                if (w8 == v) exit
            end if
            p = p + 1
        end do
        q = 1
        do while (b(q:q) == ' ' .or. b(q:q) == '-')
            q = q + 1
        end do
        n = 0
        do while (b(q:q) /= 'E')
            if (b(q:q) /= '.') then
                n = n + 1
                d(n:n) = b(q:q)
            end if
            q = q + 1
        end do
        read(b(q+1:), *) e10
        do while (n > 1)
            if (d(n:n) /= '0') exit
            n = n - 1
        end do
        if (v < 0.0_8) s = '-'
        if (e10 >= -3 .and. e10 < 7) then
            if (e10 >= 0) then
                do k = 1, e10 + 1
                    if (k <= n) then
                        s = s // d(k:k)
                    else
                        s = s // '0'
                    end if
                end do
                s = s // '.'
                if (n > e10 + 1) then
                    s = s // d(e10+2:n)
                else
                    s = s // '0'
                end if
            else
                s = s // '0.'
                do k = 1, -e10 - 1
                    s = s // '0'
                end do
                s = s // d(1:n)
            end if
        else
            s = s // d(1:1) // '.'
            if (n > 1) then
                s = s // d(2:n)
            else
                s = s // '0'
            end if
            s = s // 'E' // cb_i(int(e10, 8))
        end if
    end function cb_jfloat
)CBF";
    }
    static std::string fortran_d2_text() {
        return R"CBF(
    function cb_d2i(x) result(r)
        real(8), value :: x
        integer(4) :: r
        if (x /= x) then
            r = 0
        else if (x >= 2147483647.0_8) then
            r = 2147483647
        else if (x <= -2147483648.0_8) then
            r = -2147483647 - 1
        else
            r = int(x, 4)
        end if
    end function cb_d2i
    function cb_d2l(x) result(r)
        real(8), value :: x
        integer(8) :: r
        if (x /= x) then
            r = 0
        else if (x >= 9.223372036854775807e18_8) then
            r = huge(0_8)
        else if (x <= -9.223372036854775808e18_8) then
            r = -huge(0_8) - 1_8
        else
            r = int(x, 8)
        end if
    end function cb_d2l
)CBF";
    }
    static std::string zig_d2_text() {
        return "fn cb_d2i(x: anytype) i32 {\n    if (x != x) return 0;\n    if (x >= 2147483647.0) return 2147483647;\n    if (x <= -2147483648.0) return -2147483648;\n    return @intFromFloat(x);\n}\n"
               "fn cb_d2l(x: anytype) i64 {\n    if (x != x) return 0;\n    if (x >= 9223372036854775807.0) return 9223372036854775807;\n    if (x <= -9223372036854775808.0) return -9223372036854775807 - 1;\n    return @intFromFloat(x);\n}\n\n";
    }
    static std::string zig_div_text() {
        return "fn cb_div(a: anytype, b: @TypeOf(a)) @TypeOf(a) {\n"
               "    return if (b == -1) 0 -% a else @divTrunc(a, b);\n"
               "}\n"
               "fn cb_rem(a: anytype, b: @TypeOf(a)) @TypeOf(a) {\n"
               "    return if (b == -1) 0 else @rem(a, b);\n"
               "}\n\n";
    }
    bool fortran() const { return d_ == Dialect::Fortran; }
    bool ada() const { return d_ == Dialect::Ada; }
    bool zig() const { return d_ == Dialect::Zig; }

    void line(const std::string& s) {
        out_.append(static_cast<std::size_t>(depth_) * 4, ' ');
        out_ += s;
        out_ += '\n';
    }

    // ---- names
    bool reserved(const std::string& n) const {
        static const std::set<std::string> words = {
            // Fortran
            "program", "end", "function", "subroutine", "result", "value", "integer", "logical", "real", "character", "do", "while", "if", "then", "else", "select", "case", "default",
            "exit", "cycle", "return", "call", "contains", "module", "use", "implicit", "none", "intent", "mod", "iand", "ior", "ieor", "not", "merge", "write", "print", "int", "kind",
            "recursive", "stop", "goto", "continue", "true", "false", "and", "or", "eqv", "neqv", "len", "trim", "app", "cb_i", "cb_main", "parameter", "save", "data", "common",
            // Ada
            "abort", "abs", "abstract", "accept", "access", "aliased", "all", "array", "at", "begin", "body", "constant", "declare", "delay", "delta", "digits", "entry", "exception",
            "for", "generic", "in", "interface", "is", "limited", "loop", "new", "null", "of", "others", "out", "overriding", "package", "pragma", "private", "procedure", "protected",
            "raise", "range", "record", "rem", "renames", "requeue", "reverse", "separate", "some", "subtype", "synchronized", "tagged", "task", "terminate", "type", "until", "when",
            "with", "xor", "img", "text_io", "put_line", "put", "boolean", "string", "character", "long_long_integer", "unbounded_string", "to_unbounded_string", "to_string", "length", "element", "slice", "append", "short_integer", "short_short_integer", "ada", "command_line",
            // Zig
            "addrspace", "align", "allowzero", "anyframe", "anytype", "asm", "async", "await", "break", "callconv", "catch", "comptime", "defer", "enum", "errdefer", "error", "export",
            "extern", "fn", "inline", "linksection", "noalias", "nosuspend", "opaque", "orelse", "packed", "pub", "resume", "struct", "suspend", "switch", "test", "threadlocal", "try",
            "union", "unreachable", "usingnamespace", "var", "volatile", "self", "std", "bool", "void", "main", "undefined", "i8", "i16", "i32", "i64", "u8", "u16", "u32", "u64", "usize", "isize"};
        return words.contains(text::lower(n));
    }
    std::string mangle(const std::string& n) const {
        std::string s = n;
        if (!s.empty() && s[0] == '_') s = "u" + s;
        const bool clash = reserved(s);
        if (!clash) return s;
        return ada() ? "u_" + s : s + "_";
    }
    std::string own_name(const ir::MethodDecl& md) const {
        const auto it = static_names_.find(&md);
        return it != static_names_.end() ? it->second : fn_name(md.name.value_or(""));
    }
    std::string fn_name(const std::string& raw) const { return (raw == "main" || raw == "Main") && main_ != nullptr ? "cb_main" : mangle(raw); }
    std::string local(const std::string& n) {
        const auto it = names_.find(n);
        if (it != names_.end()) return it->second;
        std::string name = mangle(n);
        if (taken_.contains(text::lower(name))) name = ada() ? "u_" + name : name + "_";
        const std::string base = name;
        for (int i = 1; used_.contains(text::lower(name)); ++i) name = base + (ada() ? "_" : "_") + std::to_string(i);
        used_.insert(text::lower(name));
        names_[n] = name;
        return name;
    }

    // ---- the program's shape
    void gather(const ir::ClassDecl& c, bool& holder) {
        std::string kind = c.kind.value_or("class");
        const std::string q = c.qname.value_or(c.name.value_or("X"));
        if (kind == "record" && lang_ == "java") kind = "class";   // (a Java record's own members are all in the L2: components, accessors, toString, hashCode, equals)
        if (kind != "class" && kind != "interface" && !(kind == "struct" && (zig() || ada())) && !(kind == "enum" && (lang_ == "java" || lang_ == "csharp"))) decline("the " + kind + " " + q + " has no form here (structs, interfaces and enumerations are not written)");
        if (!c.typeparams.empty() || !c.tparams.empty()) decline("the generic class " + q);
        const auto* e = class_type_of(c.extends);
        const bool enumeration = kind == "enum";
        if (e != nullptr && e->name != "java.lang.Object" && e->name != "System.Object" && !classes_ok()) decline("inheritance (" + q + ")");   // (Zig: a base that is not a class of the program is refused after all are gathered)
        Cls cls;
        cls.iface = kind == "interface";
        for (const ir::TypeP& i : c.implements) {
            const auto* ic = class_type_of(i);
            if (ic == nullptr) decline("the class " + q + " implements a type that is not a class");
            cls.iface_names.push_back(ic->name);
        }
        if (cls.iface && e != nullptr && e->name != "java.lang.Object" && e->name != "System.Object") cls.iface_names.push_back(e->name);
        cls.decl = &c;
        cls.q = q;
        for (const char ch : q) cls.san += std::isalnum(static_cast<unsigned char>(ch)) ? ch : '_';
        if (!enumeration && !cls.iface && e != nullptr && e->name != "java.lang.Object" && e->name != "System.Object" && e->name != "System.ValueType" && e->name != "java.lang.Record") cls.base = e->name;
        cls.enumeration = enumeration;
        cls.value = kind == "struct";
        for (const ir::Node* m : c.members) {
            if (const auto* inner = ir::get<ir::ClassDecl>(m)) {
                gather(*inner, holder);
            } else if (const auto* md = ir::get<ir::MethodDecl>(m)) {
                const std::string k = md->kind.value_or("method");
                if (k == "ctor") {
                    cls.ctors.push_back(md);
                    continue;
                }
                if (k != "method") decline("a " + k + " (" + q + "): not written");
                if (!md->tparams.empty() || !md->typeparams.empty() || (md->sym && md->sym->varargs)) decline("a generic or variable-argument method (" + md->name.value_or("?") + ")");
                if (!md->sym || !md->sym->is_static) {
                    if (!classes_ok()) decline("the instance method " + q + "." + md->name.value_or("?") + ": the class is not written, only its static members");
                    cls.methods.push_back(md);
                    continue;
                }
                if (holder_name_.empty()) holder_name_ = q;
                methods_.push_back(md);
                static_owner_[md] = q;
            } else if (const auto* f = ir::get<ir::FieldDecl>(m)) {
                if (!f->sym->is_static) {
                    if (!classes_ok()) decline("the instance field " + q + "." + f->sym->name);
                    cls.fields.push_back(f);
                    continue;
                }
                if (holder_name_.empty()) holder_name_ = q;
                if (holder_name_ != q) decline("static fields in more than one class (" + q + ")");
                fields_.push_back(f);
            } else if (const auto* ec = ir::get<ir::EnumConst>(m); ec != nullptr && enumeration) {
                if (ec->body != nullptr) decline("an enumeration constant with a body of its own (" + q + ")");
                cls.consts.push_back(ec);
            } else if (ir::is<ir::Property>(m) || ir::is<ir::EnumConst>(m)) {
                decline("a property or enumeration constant (" + q + ")");
            }
        }
        cls.object = cls.iface || !cls.iface_names.empty() || cls.value || cls.enumeration || !cls.fields.empty() || !cls.methods.empty() || !cls.base.empty() || std::any_of(cls.ctors.begin(), cls.ctors.end(), [](const ir::MethodDecl* m) { return !m->params.empty(); });
        classes_[q] = cls;
        class_order_.push_back(q);
        holder = holder || !methods_.empty();
    }
    std::string holder_name_;
    std::map<const ir::MethodDecl*, std::string> static_owner_, static_names_;   // a static method's class, and its name where two classes have one of the same name
    std::map<std::string, std::string> static_call_names_;                        // "owner|name|arity" -> that name
    bool any_iface_ = false;

    // ---- classes (Zig): every class of a hierarchy is one record type holding the fields of all its classes and a tag; a call that can reach several
    // implementations goes through a function that switches on the tag
    struct Cls {
        const ir::ClassDecl* decl = nullptr;
        std::string q, san, base, root;
        std::vector<const ir::FieldDecl*> fields;
        std::vector<const ir::MethodDecl*> methods, ctors;
        bool enumeration = false;   // a Java enum: a class whose instances are made when the program starts, with a name and an ordinal
        std::vector<const ir::EnumConst*> consts;
        bool iface = false;    // an interface: no instances of its own, a record type shared by every class of its family; its default methods are functions over that record
        std::vector<std::string> iface_names, ifaces;   // the interfaces of the program it implements (an interface: those it extends)
        bool value = false;    // a struct: a record copied on assignment (Zig)
        bool object = false;   // written as a record (it has instance members, or it is a base or a subclass)
    };
    std::map<std::string, Cls> classes_;
    std::vector<std::string> class_order_;
    std::set<std::string> dispatchers_, tests_;   // "S|name|arity" and "T" asked for while writing
    std::string dispatcher_text_;
    bool self_used_ = false;
    std::set<std::string> refs_;   // the parameters passed by reference (Zig: pointers)
    std::string self_type_;     // the record type of the method being written ("" outside a class)
    std::string self_class_;    // its class
    std::string name_override_; // the function's name where it is not the method's
    bool is_ctor_ = false;
    bool classes_ok() const { return true; }
    static std::string call_stmt(bool fort, const std::string& c) { return fort ? "call " + c : c + ";"; }
    static bool is_ref_type(const ir::TypeP& t) { return t && std::holds_alternative<ir::ArrayType>(t->body); }
    const Cls* cls_of(const std::string& q) const {
        const auto it = classes_.find(q);
        return it == classes_.end() || !it->second.object ? nullptr : &it->second;
    }
    const Cls* cls_of_type(const ir::TypeP& t) const {
        const auto* c = class_type_of(t);
        // (`Object` inside a class is that class's own record type: one record holds every class of a hierarchy, and the parameter of an equals is a member of it)
        if (c != nullptr && (c->name == "java.lang.Object" || c->name == "System.Object") && !self_class_.empty()) return cls_of(self_class_);
        return c == nullptr ? nullptr : cls_of(c->name);
    }
    // an enum's constants are globals made when the program starts; `values()` is a global array
    std::string enum_global(const std::string& owner, const std::string& name) const {
        const auto it = classes_.find(owner);
        if (it == classes_.end() || !it->second.enumeration) decline("an enumeration constant of a type with no form here (" + where_ + ")");
        return it->second.san + "_" + name;
    }
    const Cls* enum_of(const ir::TypeP& t) const {
        const Cls* c = cls_of_type(t);
        return c != nullptr && c->enumeration ? c : nullptr;
    }
    std::string member_of(const Ex& obj, const std::string& owner, const std::string& name) const { return obj.at() + (fortran() ? "%" : ".") + field_member(owner, name); }
    std::size_t enum_ordinal(const Cls& c, const ir::Node* label) const {
        ir::SymP sym;
        if (const auto* sl = ir::get<ir::Select>(label)) sym = sl->sym;
        else if (const auto* nm = ir::get<ir::Name>(label)) sym = nm->sym;
        for (std::size_t i = 0; i < c.consts.size(); ++i)
            if (sym && c.consts[i]->sym->name == sym->name) return static_cast<std::size_t>(c.consts[i]->value.value_or(static_cast<std::int64_t>(i)));
        decline("a case label that is not a constant of the enumeration (" + where_ + ")");
    }
    std::string obj_type(const Cls& c) const { return c.value ? c.san : "Obj_" + classes_.at(c.root).san; }
    std::string class_ref(const Cls& c) const { return ada() ? "Ref_" + classes_.at(c.root).san : fortran() ? "type(" + obj_type(c) + "), pointer" : "*" + obj_type(c); }
    std::string var_type(const Cls& c) const { return c.value ? c.san : class_ref(c); }   // (a variable: a struct holds its value, an object a pointer)   // (the type of a variable that holds an object)
    // the class that supplies `name` for an object of class `c`, or null (abstract)
    // the interfaces of a class and of its base classes, those they extend included, in the order they are named
    void all_ifaces(const Cls& c, std::vector<const Cls*>& out) const {
        for (const Cls* k = &c;; k = &classes_.at(k->base)) {
            for (const std::string& i : k->ifaces) add_iface(i, out);
            if (k->base.empty()) return;
        }
    }
    void add_iface(const std::string& q, std::vector<const Cls*>& out) const {
        const Cls& i = classes_.at(q);
        if (std::find(out.begin(), out.end(), &i) != out.end()) return;
        out.push_back(&i);
        for (const std::string& p : i.ifaces) add_iface(p, out);
    }
    static bool has_body_of(const ir::MethodDecl* m) { return std::holds_alternative<ir::Node*>(m->body) ? std::get<ir::Node*>(m->body) != nullptr : !std::get<std::vector<ir::Node*>>(m->body).empty(); }
    // the class that supplies `name` for an object of class `c`, or null (abstract): a method of its class or a base class, else a default method of an interface
    const ir::MethodDecl* find_impl(const Cls& c, const std::string& name, std::size_t arity, const Cls** owner) const {
        for (const Cls* k = &c;; k = &classes_.at(k->base)) {
            for (const ir::MethodDecl* m : k->methods)
                if (m->name.value_or("") == name && m->params.size() == arity && !(m->sym && m->sym->is_static)) {
                    if (has_body_of(m)) {
                        *owner = k;
                        return m;
                    }
                    if (!has_mod(m->mods, "abstract") && !k->iface) {
                        *owner = k;
                        return m;
                    }
                    if (!k->iface) return nullptr;
                }
            if (k->base.empty()) break;
        }
        std::vector<const Cls*> ifs;
        all_ifaces(c, ifs);
        for (const Cls* i : ifs)
            for (const ir::MethodDecl* m : i->methods)
                if (m->name.value_or("") == name && m->params.size() == arity && has_body_of(m)) {
                    *owner = i;
                    return m;
                }
        return nullptr;
    }
    const ir::MethodDecl* find_decl(const Cls& c, const std::string& name, std::size_t arity) const {
        for (const Cls* k = &c;; k = &classes_.at(k->base)) {
            for (const ir::MethodDecl* m : k->methods)
                if (m->name.value_or("") == name && m->params.size() == arity) return m;
            if (k->base.empty()) break;
        }
        std::vector<const Cls*> ifs;
        all_ifaces(c, ifs);
        if (c.iface) add_iface(c.q, ifs);
        for (const Cls* i : ifs)
            for (const ir::MethodDecl* m : i->methods)
                if (m->name.value_or("") == name && m->params.size() == arity) return m;
        return nullptr;
    }
    bool is_subtype(const Cls& k, const std::string& q) const {
        for (const Cls* c = &k;; c = &classes_.at(c->base)) {
            if (c->q == q) return true;
            std::vector<const Cls*> ifs;
            for (const std::string& i : c->ifaces) add_iface(i, ifs);
            for (const Cls* i : ifs)
                if (i->q == q) return true;
            if (c->base.empty()) return false;
        }
    }
    // the classes (not the interfaces) that are `q` or inherit from it or implement it
    void descendants(const std::string& q, std::vector<const Cls*>& out) const {
        if (!any_iface_) {
            out.push_back(&classes_.at(q));
            for (const auto& [k, c] : classes_)
                if (c.object && c.base == q) descendants(k, out);
            return;
        }
        for (const std::string& k : class_order_) {
            const Cls& c = classes_.at(k);
            if (c.object && !c.iface && is_subtype(c, q)) out.push_back(&c);
        }
    }
    // every class and interface of the record type named `root`
    void family(const std::string& root, std::vector<const Cls*>& out) const {
        if (!any_iface_) return descendants(root, out);
        for (const std::string& k : class_order_)
            if (classes_.at(k).object && classes_.at(k).root == root) out.push_back(&classes_.at(k));
    }

    void collect() {
        bool holder = false;
        for (ir::Node* node : units_)
            if (const auto* u = ir::get<ir::Unit>(node)) {
                lang_ = u->lang.value_or("c");
                for (ir::Node* t : u->types)
                    if (const auto* c = ir::get<ir::ClassDecl>(t)) gather(*c, holder);
            }
        if (!holder) decline("no static members to write as a module of functions");
        for (auto& [q, c] : classes_) {   // (a base must be a class of the program, and the hierarchy's root names its record)
            if (!c.base.empty() && !classes_.contains(c.base)) decline("inheritance (" + q + ")");
            if (!c.base.empty()) {
                c.object = true;
                classes_.at(c.base).object = true;
            }
        }
        for (auto& [q, c] : classes_)
            for (const std::string& i : c.iface_names) {
                if (!classes_.contains(i) || !classes_.at(i).iface) decline("the class " + q + " implements the library interface " + i);
                c.ifaces.push_back(i);
                any_iface_ = true;
            }
        {   // the family of a class: the classes joined to it by what they extend and implement; one record type holds them all, named by the first root among them
            std::map<std::string, std::string> up;
            for (const auto& [q, c] : classes_) up[q] = q;
            const std::function<std::string(const std::string&)> find = [&](const std::string& x) {
                std::string r = x;
                while (up.at(r) != r) r = up.at(r);
                return r;
            };
            for (const auto& [q, c] : classes_) {
                if (!c.base.empty()) up[find(q)] = find(c.base);
                for (const std::string& i : c.ifaces) up[find(q)] = find(i);
            }
            for (auto& [q, c] : classes_) {
                std::string best;
                for (const std::string& m : class_order_)
                    if (find(m) == find(q) && classes_.at(m).base.empty() && (best.empty() || false)) {
                        best = m;
                        break;
                    }
                c.root = best.empty() ? q : best;
            }
        }
        {   // a static method that two classes have under one name is written with its class's name in front
            std::map<std::string, int> count;
            for (const ir::MethodDecl* m : methods_) ++count[text::lower(m->name.value_or(""))];
            for (const ir::MethodDecl* m : methods_) {
                const std::string n = m->name.value_or("");
                if (count[text::lower(n)] > 1 && n != "main" && n != "Main") static_names_[m] = mangle(classes_.at(static_owner_.at(m)).san + "_" + n);
                static_call_names_[static_owner_.at(m) + "|" + n + "|" + std::to_string(m->params.size())] = static_names_.contains(m) ? static_names_.at(m) : fn_name(n);
            }
        }
        for (const ir::MethodDecl* m : methods_) {
            const std::string n = m->name.value_or("");
            if ((n == "main" || n == "Main") && m->params.size() <= 1) main_ = m;
        }
        if (main_ == nullptr) decline("no main function to start the program");
        for (const ir::MethodDecl* m : methods_) taken_.insert(text::lower(static_names_.contains(m) ? static_names_.at(m) : fn_name(m->name.value_or(""))));
        for (const ir::FieldDecl* f : fields_) taken_.insert(text::lower(mangle(f->sym->name)));
        std::set<std::string> seen;
        for (const std::string& t : taken_) (void)seen.insert(t);
    }

    std::string enum_globals(const Cls& c) {
        std::string out;
        where_ = c.q;
        ir::TypeP type;
        if (!c.consts.empty()) type = c.consts[0]->sym->type;
        if (!type) decline("an enumeration with no constants (" + c.q + ")");
        const std::string vals = c.san + "_values", arr = ty(ir::array_of(type));
        for (const ir::EnumConst* ec : c.consts) {
            const std::string g = c.san + "_" + ec->sym->name;
            if (fortran()) out += "    " + ty(type) + " :: " + g + " => null()\n";
            else if (ada()) out += "    " + g + " : " + ty(type) + " := null;\n";
            else out += "var " + g + ": " + ty(type) + " = undefined;\n";
        }
        if (fortran()) out += "    " + arr + " :: " + vals + "(:) => null()\n";
        else if (ada()) out += "    " + vals + " : " + arr + " := null;\n";
        else out += "var " + vals + ": " + arr + " = undefined;\n";
        return out;
    }
    // the statements that make an enum's constants and the array `values()` gives, at the start of main
    void enum_start() {
        for (const std::string& q : class_order_) {
            const Cls& c = classes_.at(q);
            if (!c.enumeration) continue;
            self_class_.clear();
            where_ = c.q;
            std::string items_ada, items_zig;
            std::size_t k = 0;
            if (fortran()) emit("allocate(" + c.san + "_values(0:" + std::to_string(c.consts.size() - 1) + "))");
            for (const ir::EnumConst* ec : c.consts) {
                const std::string g = c.san + "_" + ec->sym->name;
                std::string args;
                for (std::size_t i = 0; i < ec->args.size(); ++i) args += (i ? ", " : "") + arg_value(ec->args[i], ec->ctor, i).code;
                const std::string made = c.san + "_new" + std::to_string(ctor_index(c, ec->args.size())) + (args.empty() && ada() ? "" : "(" + args + ")");
                const std::string nm = field_member(c.q, "cb_name"), ord = field_member(c.q, "cb_ordinal");
                if (fortran()) {
                    emit(g + " => " + made);
                    emit(g + "%" + nm + " = '" + ec->sym->name + "'");
                    emit(g + "%" + ord + " = " + std::to_string(ec->value.value_or(static_cast<std::int64_t>(k))));
                    emit(c.san + "_values(" + std::to_string(k) + ")%p => " + g);
                } else if (ada()) {
                    line(g + " := " + made + ";");
                    line(g + "." + nm + " := To_Unbounded_String (\"" + ec->sym->name + "\");");
                    line(g + "." + ord + " := " + std::to_string(ec->value.value_or(static_cast<std::int64_t>(k))) + ";");
                    items_ada += (k ? ", " : "") + std::to_string(k) + " => " + g;
                } else {
                    line(g + " = " + made + ";");
                    line(g + "." + nm + " = \"" + ec->sym->name + "\";");
                    line(g + "." + ord + " = " + std::to_string(ec->value.value_or(static_cast<std::int64_t>(k))) + ";");
                    items_zig += "t[" + std::to_string(k) + "] = " + g + "; ";
                }
                ++k;
            }
            const std::string e = ty(c.consts[0]->sym->type);
            if (ada()) line(c.san + "_values := new Arr_" + e + "'(" + items_ada + ");");
            if (zig()) {
                const std::string label = "blk" + std::to_string(blocks_++);
                line(c.san + "_values = " + label + ": { const t = std.heap.page_allocator.alloc(" + e + ", " + std::to_string(c.consts.size()) + ") catch unreachable; " + items_zig + "break :" + label + " t; };");
            }
        }
    }

    // ---- types
    std::string ty(const ir::TypeP& t) const {
        if (!t) decline("a value of no type");
        if (const auto* p = prim_of(t)) {
            if (is_char_type(t, lang_)) return fortran() ? "integer(4)" : ada() ? "Integer" : "u16";   // (Fortran and Ada hold a character's code in an Integer: it is written as text only where the source's type says character)
            if (p->prim == ir::Prim::F32 || p->prim == ir::Prim::F64) {
                if (!floats_ok()) decline("a floating-point number (" + where_ + ")");
                if (ada()) {
                    ada_float_ = true;
                    return p->prim == ir::Prim::F32 ? "Float" : "Long_Float";
                }
                if (fortran()) return p->prim == ir::Prim::F32 ? "real(4)" : "real(8)";
                return p->prim == ir::Prim::F32 ? "f32" : "f64";
            }
            if (p->prim == ir::Prim::Bool) return fortran() ? "logical" : ada() ? "Boolean" : "bool";
            const int bits = bits_of(p->prim);
            if (bits == 0) decline("the type " + ir::to_text(*t) + " has no form here");
            if (is_unsigned(p->prim) && !zig()) decline("an unsigned integer (" + where_ + "): " + std::string(fortran() ? "Fortran" : "Ada") + " has none in this form");
            if (fortran()) return "integer(" + std::to_string(bits / 8) + ")";
            if (ada()) return bits == 8 ? "Short_Short_Integer" : bits == 16 ? "Short_Integer" : bits == 32 ? "Integer" : "Long_Long_Integer";
            return std::string(is_unsigned(p->prim) ? "u" : "i") + std::to_string(bits);
        }
        if (is_string(t)) return fortran() ? "character(len=:), allocatable" : ada() ? "Unbounded_String" : "[]const u8";
        if (const auto* arr = std::get_if<ir::ArrayType>(&t->body)) {
            if (arr->rank != 1 || arr->count) decline("a multi-dimensional or fixed-size array (" + where_ + ")");
            if (prim_of(arr->elem) == nullptr && !((zig() || ada() || fortran()) && cls_of_type(arr->elem) != nullptr)) decline("an array of objects, strings or arrays (" + where_ + ")");
            if (fortran() && cls_of_type(arr->elem) != nullptr) {   // (an array of pointers is an array of a record that holds one)
                fort_refs_.insert(classes_.at(cls_of_type(arr->elem)->root).san);
                return "type(Ref_" + obj_type(*cls_of_type(arr->elem)) + "), pointer";
            }
            const std::string e = ty(arr->elem);
            if (fortran()) return e + ", pointer";
            if (ada()) {
                ada_arrays_.insert(e);
                return "Ref_" + e;
            }
            return "[]" + e;
        }
        if (const Cls* c = cls_of_type(t)) return var_type(*c);
        if (class_type_of(t) != nullptr) decline("the type " + class_type_of(t)->name + " (" + where_ + ")");
        decline("the type " + ir::to_text(*t) + " has no form here");
    }
    std::string zero() const { return fortran() ? "0" : "0"; }

    // ---- expressions
    static bool pure(ir::Node* n) {
        if (n == nullptr) return true;
        if (ir::is<ir::Lit>(n) || ir::is<ir::Name>(n) || ir::is<ir::TypeName>(n)) return true;
        if (const auto* s = ir::get<ir::Select>(n)) return pure(s->obj);
        if (const auto* b = ir::get<ir::Binary>(n)) {
            if (b->op == "/" || b->op == "%") {   // (by a literal that is not zero: it cannot trap)
                const auto* d = ir::get<ir::Lit>(b->right);
                const auto* v = d != nullptr ? std::get_if<std::int64_t>(&d->value) : nullptr;
                if (v == nullptr || *v == 0 || *v == -1) return false;
            }
            return pure(b->left) && pure(b->right);
        }
        if (const auto* u = ir::get<ir::Unary>(n)) return u->op != "++" && u->op != "--" && pure(u->x);
        if (const auto* p = ir::get<ir::Paren>(n)) return pure(p->x);
        if (const auto* c = ir::get<ir::Cast>(n)) return pure(c->x);
        return false;
    }

    // something that can be passed as an `in out` argument: a name, a field of one, an element of an array
    static bool variable(const ir::Node* n) {
        while (n != nullptr) {
            if (const auto* p = ir::get<ir::Paren>(n)) n = p->x;
            else if (const auto* s = ir::get<ir::Select>(n)) n = s->obj;
            else if (const auto* i = ir::get<ir::Index>(n)) n = i->arr;
            else break;
        }
        return n != nullptr && (ir::is<ir::Name>(n) || ir::is<ir::This>(n));
    }
    // a value the compiler can fold: literals, the library's limits, and operators over them
    static bool constant(ir::Node* n) {
        if (n == nullptr) return false;
        if (ir::is<ir::Lit>(n)) return true;
        if (const auto* s = ir::get<ir::Select>(n)) return ir::is<ir::TypeName>(s->obj) && s->sym && s->sym->is_static && (s->sym->owner.value_or("").starts_with("java.") || s->sym->owner.value_or("").starts_with("System."));
        if (const auto* p = ir::get<ir::Paren>(n)) return constant(p->x);
        if (const auto* u = ir::get<ir::Unary>(n)) return u->op != "++" && u->op != "--" && constant(u->x);
        if (const auto* b = ir::get<ir::Binary>(n)) return constant(b->left) && constant(b->right);
        if (const auto* c = ir::get<ir::Cast>(n)) return constant(c->x);
        return false;
    }

    Ex expr(ir::Node* n) {
        if (n == nullptr) decline("a missing expression");
        return ir::visit(*n, [&](const auto& k) -> Ex { return expr_of(n, k); });
    }
    template <class K> Ex expr_of(ir::Node* n, const K&) { decline(std::string(ir::kind_name(*n)) + " has no form here (" + where_ + ")"); }

    Ex expr_of(ir::Node* n, const ir::Lit& l) {
        if (const auto* b = std::get_if<bool>(&l.value)) return {fortran() ? (*b ? ".true." : ".false.") : ada() ? (*b ? "True" : "False") : (*b ? "true" : "false"), true};
        if (const auto* i = std::get_if<std::int64_t>(&l.value)) {
            const auto* p = prim_of(n->type);
            if (p != nullptr && (p->prim == ir::Prim::F32 || p->prim == ir::Prim::F64)) {
                if (!floats_ok()) decline("a floating-point number (" + where_ + ")");
                return {std::to_string(*i) + ".0" + (fortran() ? (p->prim == ir::Prim::F32 ? "_4" : "_8") : ""), *i >= 0};
            }
            if (is_char_type(n->type, lang_)) return {std::to_string(*i), true};
            if (*i < -2147483647 && !(p != nullptr && p->prim == ir::Prim::I64)) decline("the smallest 32-bit integer written as a literal (" + where_ + ")");
            if (*i == std::numeric_limits<std::int64_t>::min()) decline("the smallest 64-bit integer written as a literal (" + where_ + ")");
            std::string s = std::to_string(*i);
            if (fortran() && p != nullptr) s += "_" + std::to_string(std::max(1, bits_of(p->prim) / 8));
            return {*i < 0 ? (zig() ? s : "(" + s + ")") : s, !(*i < 0 && zig())};
        }
        if (const auto* u = std::get_if<std::uint64_t>(&l.value)) {
            if (!zig()) decline("an unsigned integer (" + where_ + ")");
            return {std::to_string(*u), true};
        }
        if (const auto* d = std::get_if<double>(&l.value)) {
            if (!floats_ok() || std::isnan(*d) || std::isinf(*d)) decline("a floating-point number (" + where_ + ")");
            std::string t = std::format("{}", *d);
            if (t.find_first_of(".eE") == std::string::npos) t += ".0";
            if (const auto e = t.find('e'); e != std::string::npos && t.substr(0, e).find('.') == std::string::npos) t.insert(e, ".0");   // (Ada wants the point in a mantissa)
            if (fortran()) t += prim_of(n->type) != nullptr && prim_of(n->type)->prim == ir::Prim::F32 ? "_4" : "_8";
            return {t, *d >= 0};
        }
        if (const auto* text = std::get_if<std::string>(&l.value)) {
            if (is_char_type(n->type, lang_)) {   // (a character written as text: its code)
                if (text->size() != 1 || static_cast<unsigned char>((*text)[0]) >= 0x80) decline("a character that is not ASCII (" + where_ + ")");
                return {std::to_string(static_cast<unsigned char>((*text)[0])), true};
            }
            std::vector<Piece> one(1);
            one[0].lit = true;
            one[0].text = *text;
            return string_value(one);
        }
        decline("a literal of a kind with no form here (" + where_ + ")");
    }
    Ex expr_of(ir::Node*, const ir::Paren& p) { return expr(p.x); }
    Ex expr_of(ir::Node*, const ir::Name& n) {
        if (n.sym->kind == ir::SymKind::Local || n.sym->kind == ir::SymKind::Param) {
            if (ignored_.contains(n.sym->name)) decline("the program's command-line arguments (" + where_ + ")");
            if (zig() && refs_.contains(n.sym->name)) return {local(n.sym->name) + ".*", true};
            return {local(n.sym->name), true};
        }
        if (n.sym->kind == ir::SymKind::Field && !n.sym->is_static && !self_type_.empty()) {
            self_used_ = true;
            return {std::string(ada() ? "Self." : fortran() ? "self%" : "self.") + field_member(n.sym->owner.value_or(""), n.sym->name), true};
        }
        if (n.sym->kind == ir::SymKind::EnumConst) return {enum_global(n.sym->owner.value_or(""), n.sym->name), true};
        if (n.sym->kind == ir::SymKind::Field || n.sym->kind == ir::SymKind::Global) return {mangle(n.sym->name), true};
        decline("the name " + n.sym->name + " has no form here (" + where_ + ")");
    }
    std::string field_member(const std::string& owner, const std::string& name) const {
        const auto it = classes_.find(owner);
        if (it == classes_.end()) decline("a field of the class " + owner + " (" + where_ + ")");
        return "f_" + it->second.san + "_" + name;
    }
    Ex expr_of(ir::Node*, const ir::This&) {
        if (self_type_.empty()) decline("this outside a class (" + where_ + ")");
        self_used_ = true;
        return {ada() ? "Self" : "self", true};
    }
    Ex expr_of(ir::Node* n, const ir::InstanceOf& i) {
        if (i.binding != nullptr) decline("a type test with a pattern variable (" + where_ + ")");
        const Cls* c = cls_of_type(i.test);
        if (c == nullptr || cls_of_type(i.x->type) == nullptr) decline("a type test of that kind (" + where_ + ")");
        tests_.insert(c->q);
        (void)n;
        return {"is_" + c->san + "(" + expr(i.x).code + ")", true};
    }
    Ex expr_of(ir::Node* n, const ir::New& nw) {
        const Cls* c = cls_of_type(n->type);
        if (c == nullptr || nw.body != nullptr || nw.outer != nullptr) decline("new of a class with no form here (" + where_ + ")");
        const std::size_t k = ctor_index(*c, nw.args.size());
        std::string args;
        for (std::size_t i = 0; i < nw.args.size(); ++i) args += (i ? ", " : "") + arg_value(nw.args[i], nw.sym, i).code;
        if (ada() && nw.args.empty()) return {c->san + "_new" + std::to_string(k), true};
        return {c->san + "_new" + std::to_string(k) + "(" + args + ")", true};
    }
    // the position of the constructor with `arity` parameters (a class that declares none has the one, empty)
    std::size_t ctor_index(const Cls& c, std::size_t arity) const {
        std::size_t found = c.ctors.size(), hits = 0;
        for (std::size_t i = 0; i < c.ctors.size(); ++i)
            if (c.ctors[i]->params.size() == arity) {
                found = i;
                ++hits;
            }
        if (c.ctors.empty() && arity == 0) return 0;
        if (hits != 1) decline("constructors of " + c.q + " that cannot be told apart by their number of arguments (" + where_ + ")");
        return found;
    }
    Ex expr_of(ir::Node*, const ir::Select& s) {
        if (s.sym->kind == ir::SymKind::EnumConst) return {enum_global(s.sym->owner.value_or(""), s.sym->name), true};
        if (s.sym->owner.value_or("") == "System.String" && s.sym->name == "Length") return string_length(expr(s.obj));
        {
            static const std::map<std::pair<std::string, std::string>, std::pair<std::string, int>> limits = {   // (type, 1 maximum / 0 minimum) of the library's constants
                {{"java.lang.Integer", "MAX_VALUE"}, {"i32", 1}}, {{"java.lang.Integer", "MIN_VALUE"}, {"i32", 0}}, {{"java.lang.Long", "MAX_VALUE"}, {"i64", 1}},
                {{"java.lang.Long", "MIN_VALUE"}, {"i64", 0}}, {{"System.Int32", "MaxValue"}, {"i32", 1}}, {{"System.Int32", "MinValue"}, {"i32", 0}},
                {{"System.Int64", "MaxValue"}, {"i64", 1}}, {{"System.Int64", "MinValue"}, {"i64", 0}}};
            if (const auto it = limits.find({s.sym->owner.value_or(""), s.sym->name}); it != limits.end()) {
                const bool big = it->second.first == "i64", max = it->second.second == 1;
                const std::string v = big ? (max ? "9223372036854775807" : "9223372036854775808") : (max ? "2147483647" : "2147483648");
                if (zig()) return {"@as(" + it->second.first + ", std.math." + (max ? "maxInt(" : "minInt(") + it->second.first + "))", true};
                if (ada()) return {std::string(big ? "Long_Long_Integer'" : "Integer'") + (max ? "Last" : "First"), true};
                return {std::string(max ? "huge(0_" : "-huge(0_") + (big ? "8" : "4") + ")" + (max ? "" : " - 1_" + std::string(big ? "8" : "4")), max};
            }
        }
        if (ir::is<ir::TypeName>(s.obj) && s.sym->is_static) return {mangle(s.sym->name), true};
        if (!s.sym->is_static && !ir::is<ir::TypeName>(s.obj) && cls_of_type(s.obj->type) != nullptr) return {expr(s.obj).at() + (fortran() ? "%" : ".") + field_member(s.sym->owner.value_or(""), s.sym->name), true};
        decline("the member " + s.sym->name + " has no form here (" + where_ + ")");
    }
    Ex string_length(const Ex& o) const {
        if (zig()) return {"@as(i32, @intCast(" + o.at() + ".len))", true};
        if (ada()) return {"Length (" + o.code + ")", true};
        return {"len(" + o.code + ")", true};
    }
    Ex expr_of(ir::Node*, const ir::Index& i) {
        const auto* one = std::get_if<ir::Node*>(&i.index);
        if (one == nullptr || i.sym || !is_array(i.arr->type)) decline("an index of a kind with no form here (" + where_ + ")");
        const Ex a = expr(i.arr), k = expr(*one);
        if (zig()) return {a.at() + "[" + (ir::is<ir::Lit>(*one) ? k.code : "@as(usize, @intCast(" + k.code + "))") + "]", true};
        return {a.at() + "(" + k.code + ")" + (fortran() && cls_of_type(std::get<ir::ArrayType>(i.arr->type->body).elem) != nullptr ? "%p" : ""), true};
    }
    Ex expr_of(ir::Node*, const ir::Length& l) {
        const Ex a = expr(l.arr);
        if (zig()) return {"@as(i32, @intCast(" + a.at() + ".len))", true};
        if (ada()) return {"Integer (" + a.at() + "'Length)", true};
        return {"size(" + a.code + ")", true};
    }
    // `new T[n]` and `new T[] {a, b}`: Fortran can only make one as the whole of an assignment (see make_array)
    Ex expr_of(ir::Node* n, const ir::NewArray& na) {
        if (na.dims.size() > 1 || (prim_of(na.elem) == nullptr && !((zig() || ada() || fortran()) && cls_of_type(na.elem) != nullptr && (!na.init.empty() || cls_of_type(na.elem)->value || fortran())))) decline("an array of several dimensions or of objects (" + where_ + ")");
        if (fortran()) {   // Fortran allocates in a statement: a temporary made just before the one that uses it
            const std::string tmp = "cb_a" + std::to_string(blocks_++);
            decls_.push_back(ty(ir::array_of(na.elem)) + " :: " + tmp + "(:)");
            make_array(tmp, na);
            return {tmp, true};
        }
        const std::string e = ty(na.elem);
        const bool boolean = prim_of(na.elem) != nullptr && prim_of(na.elem)->prim == ir::Prim::Bool;
        if (ada()) {
            const std::string dflt = cls_of_type(na.elem) != nullptr ? (cls_of_type(na.elem)->value ? "<>" : "null") : boolean ? "False" : is_float(na.elem) ? "0.0" : "0";
            if (na.init.empty() && !na.dims.empty()) return {"new Arr_" + e + "'(0 .. " + arith("-", expr(na.dims[0]), Ex{"1", true}, false).code + " => " + dflt + ")", true};
            std::string items;
            for (std::size_t k = 0; k < na.init.size(); ++k) items += (k ? ", " : "") + std::to_string(k) + " => " + coerce(expr(na.init[k]), na.init[k]->type, na.elem).code;
            if (na.init.empty()) return {"new Arr_" + e + "'(1 .. 0 => " + dflt + ")", true};
            return {"new Arr_" + e + "'(" + items + ")", true};
        }
        const std::string label = "blk" + std::to_string(blocks_++);
        std::string count = na.init.empty() ? "@as(usize, @intCast(" + expr(na.dims.at(0)).code + "))" : std::to_string(na.init.size());
        std::string body = label + ": { const t = std.heap.page_allocator.alloc(" + e + ", " + count + ") catch unreachable; ";
        if (na.init.empty()) body += std::string("@memset(t, ") + (cls_of_type(na.elem) != nullptr ? e + "{}" : boolean ? "false" : "0") + "); ";
        for (std::size_t k = 0; k < na.init.size(); ++k) body += "t[" + std::to_string(k) + "] = " + coerce(expr(na.init[k]), na.init[k]->type, na.elem).code + "; ";
        (void)n;
        return {body + "break :" + label + " t; }", true};
    }
    Ex expr_of(ir::Node*, const ir::Unary& u) {
        if (u.op == "++" || u.op == "--") {
            // an increment used as a value, inside an assignment statement (`log[top++] = v`): done before the statement, its old (or new) value is what is used
            if (!hoist_ok_ || !pure(u.x)) decline("an increment whose value is used (" + where_ + ")");
            const Ex t = expr(u.x);
            const std::string v = arith(u.op == "++" ? "+" : "-", t, Ex{"1", true}, false).code;
            std::string tmp = t.code;
            if (u.postfix) {
                tmp = "cb_t" + std::to_string(blocks_++);
                if (zig()) line("const " + tmp + " = " + t.code + ";");
                else {
                    decls_.push_back(fortran() ? ty(u.x->type) + " :: " + tmp : tmp + " : " + ty(u.x->type));
                    emit(tmp + (fortran() ? " = " : " := ") + t.code + (fortran() ? "" : ";"));
                }
            }
            emit(t.code + (fortran() || zig() ? " = " : " := ") + v + (fortran() ? "" : ";"));
            return {tmp, true};
        }
        const Ex x = (u.op == "~" || u.op == "-") ? typed_literal(u.x, expr(u.x)) : expr(u.x);
        const auto* p = prim_of(u.x->type);
        const bool boolean = p != nullptr && p->prim == ir::Prim::Bool;
        if (u.op == "+") return x;
        if (u.op == "!" || (u.op == "~" && boolean)) return {fortran() ? ".not. " + x.at() : ada() ? "not " + x.at() : "!" + x.at(), false};
        if (u.op == "-") return {zig() && !is_float(u.x->type) ? "-%" + x.at() : "-" + x.at(), false};
        if (u.op == "~") {
            if (ada()) decline("a bitwise complement (" + where_ + "): Ada has it on modular types only");
            return {fortran() ? "not(" + x.code + ")" : "~" + x.at(), fortran()};
        }
        decline("the unary operator " + u.op + " (" + where_ + ")");
    }
    // `l op r` for the operands' type `boolean` or integer
    Ex arith(const std::string& op, const Ex& l, const Ex& r, bool boolean) {
        if (op == "&&" || op == "||") return {l.at() + (fortran() ? (op == "&&" ? " .and. " : " .or. ") : ada() ? (op == "&&" ? " and then " : " or else ") : (op == "&&" ? " and " : " or ")) + r.at(), false};
        if (op == "==" || op == "!=") {
            if (fortran() && boolean) return {l.at() + (op == "==" ? " .eqv. " : " .neqv. ") + r.at(), false};
            const std::string o = fortran() ? (op == "==" ? "==" : "/=") : ada() ? (op == "==" ? "=" : "/=") : op;
            return {l.at() + " " + o + " " + r.at(), false};
        }
        if (op == "<" || op == "<=" || op == ">" || op == ">=") return {l.at() + " " + op + " " + r.at(), false};
        if (op == "+" || op == "-" || op == "*") return {l.at() + " " + (zig() ? op + "%" : op) + " " + r.at(), false};
        if (op == "/") return zig() ? Ex{"@divTrunc(" + l.code + ", " + r.code + ")", true} : Ex{l.at() + " / " + r.at(), false};
        if (op == "%") return zig() ? Ex{"@rem(" + l.code + ", " + r.code + ")", true} : ada() ? Ex{l.at() + " rem " + r.at(), false} : Ex{"mod(" + l.code + ", " + r.code + ")", true};
        if (op == "&" || op == "|" || op == "^") {
            if (boolean) {
                if (zig()) decline("a bitwise operator on booleans (" + where_ + ")");
                const bool a = op == "&", o = op == "|";
                return {l.at() + (fortran() ? (a ? " .and. " : o ? " .or. " : " .neqv. ") : (a ? " and " : o ? " or " : " xor ")) + r.at(), false};
            }
            if (ada()) decline("a bitwise operator on integers (" + where_ + "): Ada has them on modular types only");
            if (fortran()) return {std::string(op == "&" ? "iand(" : op == "|" ? "ior(" : "ieor(") + l.code + ", " + r.code + ")", true};
            return {l.at() + " " + op + " " + r.at(), false};
        }
        decline("the operator " + op + " (" + where_ + ")");
    }
    // `x` (of type `from`) as the integer type `to`, where `to` is the wider: Ada and Zig do not widen by themselves
    Ex coerce(const Ex& x, const ir::TypeP& from, const ir::TypeP& to) {
        const auto* fp = prim_of(from);
        const auto* tp = prim_of(to);
        if (fp != nullptr && tp != nullptr && fortran() && is_float(to) && (bits_of(fp->prim) != 0 || (is_float(from) && fp->prim != tp->prim))) return {"real(" + x.code + ", " + (tp->prim == ir::Prim::F32 ? "4" : "8") + ")", true};
        if (fp != nullptr && tp != nullptr && floats_ok() && is_float(to) && bits_of(fp->prim) != 0) return ada() ? Ex{ty(to) + " (" + x.code + ")", true} : Ex{"@as(" + ty(to) + ", @floatFromInt(" + x.code + "))", true};
        if (fp != nullptr && tp != nullptr && floats_ok() && is_float(to) && is_float(from) && fp->prim == ir::Prim::F32 && tp->prim == ir::Prim::F64) return ada() ? Ex{"Long_Float (" + x.code + ")", true} : Ex{"@as(f64, " + x.code + ")", true};
        if (fp == nullptr || tp == nullptr || fortran()) return x;
        const bool as_int = ada() && is_char_type(from, lang_);   // (Ada holds a character's code in an Integer)
        const int fb = as_int ? 32 : bits_of(fp->prim), tb = bits_of(tp->prim);
        if (fb == 0 || tb == 0 || fb >= tb || (!as_int && is_unsigned(fp->prim) != is_unsigned(tp->prim))) return x;
        return ada() ? Ex{ty(to) + " (" + x.code + ")", true} : Ex{"@as(" + ty(to) + ", " + x.code + ")", true};
    }
    static ir::TypeP wider_float(const ir::TypeP& a, const ir::TypeP& b) { return prim_of(a)->prim == ir::Prim::F64 ? a : b; }
    ir::TypeP wider(const ir::TypeP& a, const ir::TypeP& b) const {
        const auto* ap = prim_of(a);
        const auto* bp = prim_of(b);
        if (ap == nullptr || bp == nullptr) return a;
        return bits_of(bp->prim) > bits_of(ap->prim) ? b : a;
    }
    // Java and C# take a shift's count modulo the width. Zig: std.math.shl/shr (arithmetic for a signed value); Fortran: shiftl, shifta (arithmetic), shiftr (logical).
    // Zig evaluates arithmetic on two bare literals as comptime_int, which does not wrap and has no bit width: a literal that meets another is given its type.
    Ex typed_literal(ir::Node* n, Ex x) {
        const ir::Node* in = n;
        while (const auto* p = ir::get<ir::Paren>(in)) in = p->x;
        if (zig() && ir::is<ir::Lit>(in) && prim_of(n->type) != nullptr && bits_of(prim_of(n->type)->prim) != 0 && x.code.find("@as(") == std::string::npos) return {"@as(" + ty(n->type) + ", " + x.code + ")", true};
        return x;
    }
    Ex shift(const ir::Binary& b) {
        const auto* lp = prim_of(b.left->type);
        if (lp == nullptr || bits_of(lp->prim) == 0) decline("a shift of that type (" + where_ + ")");
        if (ada()) {
            const auto* ll = ir::get<ir::Lit>(b.left);
            const auto* rl = ir::get<ir::Lit>(b.right);
            const auto* lv = ll != nullptr ? std::get_if<std::int64_t>(&ll->value) : nullptr;
            const auto* rv = rl != nullptr ? std::get_if<std::int64_t>(&rl->value) : nullptr;
            if (lv != nullptr && rv != nullptr && (b.op == "<<" || b.op == ">>") && bits_of(lp->prim) >= 32) {   // (a constant: its value, as the source's arithmetic gives it)
                const int width = bits_of(lp->prim), cnt = static_cast<int>(*rv & (width - 1));
                std::int64_t v = b.op == "<<" ? static_cast<std::int64_t>(static_cast<std::uint64_t>(*lv) << cnt) : *lv >> cnt;
                if (width == 32) v = static_cast<std::int32_t>(v);
                return {v < 0 ? "(" + std::to_string(v) + ")" : std::to_string(v), true};
            }
            decline("a shift (" + where_ + "): Ada has them on modular types only");
        }
        const int bits = bits_of(lp->prim) == 64 ? 64 : (bits_of(lp->prim) < 32 ? 32 : bits_of(lp->prim));
        if (bits_of(lp->prim) < 32) decline("a shift of a value narrower than 32 bits (" + where_ + ")");
        const int mask = bits - 1;
        const Ex x = typed_literal(b.left, expr(b.left));
        std::string c;
        if (const auto* l = ir::get<ir::Lit>(b.right); l != nullptr && std::holds_alternative<std::int64_t>(l->value)) c = std::to_string(std::get<std::int64_t>(l->value) & mask);
        else c = (fortran() ? "iand(" + expr(b.right).code + ", " + std::to_string(mask) + ")" : "(" + expr(b.right).at() + " & " + std::to_string(mask) + ")");
        const bool uns = is_unsigned(lp->prim);
        if (fortran()) {
            if (uns) decline("an unsigned shift (" + where_ + ")");
            const char* f = b.op == "<<" ? "shiftl" : b.op == ">>" ? "shifta" : "shiftr";
            return {std::string(f) + "(" + x.code + ", " + c + ")", true};
        }
        const std::string t = ty(b.left->type);
        if (b.op == "<<") return {"std.math.shl(" + t + ", " + x.code + ", " + c + ")", true};
        if (b.op == ">>" || uns) return {"std.math.shr(" + t + ", " + x.code + ", " + c + ")", true};
        const std::string u = "u" + t.substr(1);
        return {"@as(" + t + ", @bitCast(std.math.shr(" + u + ", @as(" + u + ", @bitCast(" + x.code + ")), " + c + ")))", true};
    }
    Ex expr_of(ir::Node* n, const ir::Binary& b) {
        if (b.sym) decline("an operator the program defines (" + where_ + ")");
        if (b.overflow && *b.overflow == ir::Overflow::Trap) decline("checked arithmetic (" + where_ + ")");
        if (b.lift != ir::Lift::None || b.coalesce) decline("a null-propagating operator (" + where_ + ")");
        if (b.op == "<<" || b.op == ">>" || b.op == ">>>") return shift(b);
        if (fortran() && !is_float(b.left->type) && !is_float(b.right->type) && (b.op == "+" || b.op == "-" || b.op == "*") && constant(b.left) && constant(b.right))
            decline("arithmetic on two constants (" + where_ + "): gfortran folds it in a wider type, so a result that wraps would not");
        if (is_string(b.left->type) || is_string(b.right->type)) {
            if (b.op == "+" && is_string(n->type)) {
                std::vector<Piece> ps;
                pieces(n, ps);
                return string_value(ps);
            }
            if ((b.op == "==" || b.op == "!=") && is_string(b.left->type) && is_string(b.right->type)) {
                const Ex l = expr(b.left), r = expr(b.right);
                const bool eq = b.op == "==";
                if (zig()) return {std::string(eq ? "" : "!") + "std.mem.eql(u8, " + l.code + ", " + r.code + ")", eq};
                return {l.at() + (fortran() ? (eq ? " == " : " /= ") : (eq ? " = " : " /= ")) + r.at(), false};
            }
            decline("a string operation with no form here (" + where_ + ")");
        }
        if ((b.op == "&&" || b.op == "||") && fortran() && !pure(b.right)) decline("a " + b.op + " whose right side has effects (" + where_ + "): Fortran does not short-circuit");
        if (floats_ok() && (is_float(b.left->type) || is_float(b.right->type))) {   // (the narrower side is converted, as the sources do)
            if (b.op == "%") decline("a remainder of floating-point numbers (" + where_ + ")");
            const ir::TypeP w = is_float(b.left->type) && is_float(b.right->type) ? wider_float(b.left->type, b.right->type) : is_float(b.left->type) ? b.left->type : b.right->type;
            const Ex l = coerce(expr(b.left), b.left->type, w), r = coerce(expr(b.right), b.right->type, w);
            const bool cmp = b.op == "==" || b.op == "!=" || b.op == "<" || b.op == "<=" || b.op == ">" || b.op == ">=";
            if (cmp || b.op == "+" || b.op == "-" || b.op == "*" || b.op == "/") return {l.at() + " " + (ada() || fortran() ? (b.op == "==" && ada() ? "=" : b.op == "!=" ? "/=" : b.op) : b.op) + " " + r.at(), false};
            decline("the operator " + b.op + " on floating-point numbers (" + where_ + ")");
        }
        const auto* lp = prim_of(b.left->type);
        const bool boolean = lp != nullptr && lp->prim == ir::Prim::Bool;
        if (const Cls* oc = cls_of_type(b.left->type); oc != nullptr && !oc->value && (b.op == "==" || b.op == "!=") && cls_of_type(b.right->type) != nullptr) {   // (the same object: a pointer compared with a pointer)
            const Ex l = expr(b.left), r = expr(b.right);
            const bool eq = b.op == "==";
            if (fortran()) return {std::string(eq ? "" : ".not. ") + "associated(" + l.code + ", " + r.code + ")", eq};
            return {l.at() + (ada() ? (eq ? " = " : " /= ") : (eq ? " == " : " != ")) + r.at(), false};
        }
        if (class_type_of(b.left->type) != nullptr) decline("a comparison of objects (" + where_ + ")");
        if (zig() && (b.op == "/" || b.op == "%") && !boolean) {   // (the smallest value over -1 is the value itself in the sources; Zig's safety check panics)
            const auto* d = ir::get<ir::Lit>(b.right);
            const auto* v = d != nullptr ? std::get_if<std::int64_t>(&d->value) : nullptr;
            if (v == nullptr || *v == -1 || *v == 0) {
                zig_div_ = true;
                const ir::TypeP w = wider(b.left->type, b.right->type);
                return {std::string(b.op == "/" ? "cb_div(" : "cb_rem(") + coerce(expr(b.left), b.left->type, w).code + ", " + coerce(expr(b.right), b.right->type, w).code + ")", true};
            }
        }
        const bool compare = b.op == "==" || b.op == "!=" || b.op == "<" || b.op == "<=" || b.op == ">" || b.op == ">=" || b.op == "+" || b.op == "-" || b.op == "*" || b.op == "/" || b.op == "%" || b.op == "&" || b.op == "|" || b.op == "^";
        if (compare && !boolean) {
            const ir::TypeP w = wider(b.left->type, b.right->type);
            Ex l = expr(b.left), r = expr(b.right);
            const auto bare = [](const ir::Node* n) {
                while (const auto* p = ir::get<ir::Paren>(n)) n = p->x;
                return ir::is<ir::Lit>(n);
            };
            if (bare(b.left) && bare(b.right)) l = typed_literal(b.left, l);   // (two literals: comptime_int would not wrap)
            return arith(b.op, coerce(l, b.left->type, w), coerce(r, b.right->type, w), boolean);
        }
        return arith(b.op, expr(b.left), expr(b.right), boolean);
    }
    Ex expr_of(ir::Node*, const ir::Cond& c) {
        if (fortran()) {
            if (!pure(c.then) || !pure(c.orelse)) decline("a conditional expression with effects in its branches (" + where_ + "): merge() evaluates both");
            return {"merge(" + expr(c.then).code + ", " + expr(c.orelse).code + ", " + expr(c.cond).code + ")", true};
        }
        if (ada()) return {"(if " + expr(c.cond).code + " then " + expr(c.then).code + " else " + expr(c.orelse).code + ")", true};
        return {"(if (" + expr(c.cond).code + ") " + expr(c.then).code + " else " + expr(c.orelse).code + ")", true};
    }
    Ex expr_of(ir::Node* n, const ir::Cast& c) {
        if (cls_of_type(n->type) != nullptr && cls_of_type(c.x->type) != nullptr) return expr(c.x);
        if (const Cls* en = enum_of(c.x->type); en != nullptr && prim_of(n->type) != nullptr && prim_of(n->type)->prim == ir::Prim::I32) return {member_of(expr(c.x), en->q, "cb_ordinal"), true};   // (C#: the number of the constant)   // (one record type: a pointer is a pointer)
        const auto* tp = prim_of(n->type);
        const auto* fp = prim_of(c.x->type);
        if (tp == nullptr || fp == nullptr) decline("a conversion with no form here (" + where_ + ")");
        if (floats_ok() && (is_float(n->type) || is_float(c.x->type))) {
            if (is_float(n->type)) {
                if (fortran()) return {"real(" + expr(c.x).code + ", " + (tp->prim == ir::Prim::F32 ? "4" : "8") + ")", true};
                if (ada()) return {ty(n->type) + " (" + expr(c.x).code + ")", true};
                if (is_float(c.x->type)) return {"@as(" + ty(n->type) + ", @floatCast(" + expr(c.x).code + "))", true};
                return {"@as(" + ty(n->type) + ", @floatFromInt(" + expr(c.x).code + "))", true};
            }
            if (tp->prim != ir::Prim::I32 && tp->prim != ir::Prim::I64) decline("a conversion of a floating-point number to that type (" + where_ + ")");
            if (fortran()) {
                fort_d2_ = true;
                return {std::string(tp->prim == ir::Prim::I32 ? "cb_d2i(real(" : "cb_d2l(real(") + expr(c.x).code + ", 8))", true};
            }
            if (ada()) return {std::string(tp->prim == ir::Prim::I32 ? "Cb_D2I (Long_Float (" : "Cb_D2L (Long_Float (") + expr(c.x).code + "))", true};
            zig_d2_ = true;
            return {std::string(tp->prim == ir::Prim::I32 ? "cb_d2i(" : "cb_d2l(") + expr(c.x).code + ")", true};
        }
        if (tp->prim == fp->prim) return expr(c.x);
        const int tb = bits_of(tp->prim), fb = bits_of(fp->prim);
        if (tb == 0 || fb == 0) decline("a conversion between booleans and integers (" + where_ + ")");
        if (const auto* l = ir::get<ir::Lit>(c.x); l != nullptr && std::holds_alternative<std::int64_t>(l->value)) {   // (a constant converts when written)
            std::int64_t v = std::get<std::int64_t>(l->value);
            if (tb < 64) {
                const std::uint64_t m = (std::uint64_t{1} << tb) - 1;
                std::uint64_t u = static_cast<std::uint64_t>(v) & m;
                if (!is_unsigned(tp->prim) && (u >> (tb - 1)) != 0) v = static_cast<std::int64_t>(u) - static_cast<std::int64_t>(std::uint64_t{1} << tb);
                else v = static_cast<std::int64_t>(u);
            }
            if (!is_unsigned(tp->prim) || v >= 0) {
                if (v == std::numeric_limits<std::int64_t>::min()) decline("the smallest 64-bit integer written as a literal (" + where_ + ")");
                const std::string t = std::to_string(v);
                if (fortran()) return {v < 0 ? "(" + t + "_" + std::to_string(tb / 8) + ")" : t + "_" + std::to_string(tb / 8), true};
                return {zig() ? (v < 0 ? "@as(" + ty(n->type) + ", " + t + ")" : "@as(" + ty(n->type) + ", " + t + ")") : (v < 0 ? "(" + t + ")" : t), true};
            }
        }
        const Ex x = typed_literal(c.x, expr(c.x));
        const std::string to = ty(n->type);
        const bool widening = tb > fb && (is_unsigned(tp->prim) == is_unsigned(fp->prim) || (!is_unsigned(tp->prim) && is_unsigned(fp->prim)));
        if (widening) return fortran() ? Ex{"int(" + x.code + ", " + std::to_string(tb / 8) + ")", true} : ada() ? Ex{to + " (" + x.code + ")", true} : Ex{"@as(" + to + ", " + x.code + ")", true};
        if (!zig()) decline("a narrowing or sign-changing conversion (" + where_ + "): " + std::string(fortran() ? "Fortran" : "Ada") + " does not wrap it");
        if (tb == fb) return {"@as(" + to + ", @bitCast(" + x.code + "))", true};
        if (is_unsigned(tp->prim) == is_unsigned(fp->prim)) return {"@as(" + to + ", @truncate(" + x.code + "))", true};
        if (tb > fb) {   // signed to a wider unsigned: sign-extend, then reinterpret
            const std::string wide = std::string(is_unsigned(fp->prim) ? "u" : "i") + std::to_string(tb);
            return {"@as(" + to + ", @bitCast(@as(" + wide + ", " + x.code + ")))", true};
        }
        {   // (reinterpret at the source's width in the target's signedness, then truncate)
            const std::string via = std::string(is_unsigned(tp->prim) ? "u" : "i") + std::to_string(fb);
            return {"@as(" + to + ", @truncate(@as(" + via + ", @bitCast(" + x.code + "))))", true};
        }
    }
    Ex expr_of(ir::Node*, const ir::Call& c) {
        if (!c.sym) decline("a call with no symbol");
        const std::string owner = c.sym->owner.value_or(""), name = c.sym->name;
        if (owner == "java.io.PrintStream" || owner == "System.Console") decline("a write used as a value (" + where_ + ")");
        if ((owner == "java.lang.String" || owner == "System.String") && c.target != nullptr) {
            const Ex o = expr(c.target);
            if (name == "length") return string_length(o);
            if (name == "equals" || name == "Equals") {
                const Ex r = expr(c.args.at(0));
                if (zig()) return {"std.mem.eql(u8, " + o.code + ", " + r.code + ")", true};
                return {"(" + o.at() + (fortran() ? " == " : " = ") + r.at() + ")", true};
            }
        }
        if (const Cls* en = c.target != nullptr && !ir::is<ir::TypeName>(c.target) ? enum_of(c.target->type) : nullptr; en != nullptr && c.args.empty() && (name == "ordinal" || name == "name" || name == "toString") && find_decl(*en, name, 0) == nullptr)
            return {member_of(expr(c.target), en->q, name == "ordinal" ? "cb_ordinal" : "cb_name"), true};
        if (owner == "System.Enum" && name == "GetValues" && c.args.size() == 1)
            if (const auto* cl = ir::get<ir::ClassLit>(c.args[0]); cl != nullptr && class_type_of(cl->of) != nullptr)
                if (const auto it = classes_.find(class_type_of(cl->of)->name); it != classes_.end() && it->second.enumeration) return {it->second.san + "_values", true};
        if (c.sym->is_static && c.args.empty() && name == "values")
            if (const auto it = classes_.find(owner); it != classes_.end() && it->second.enumeration) return {it->second.san + "_values", true};
        if (owner == "java.lang.Integer" && name == "hashCode" && c.args.size() == 1) return expr(c.args[0]);
        if (owner == "java.lang.Boolean" && name == "hashCode" && c.args.size() == 1) {
            const Ex b = expr(c.args[0]);
            if (zig()) return {"@as(i32, if (" + b.code + ") 1231 else 1237)", true};
            if (ada()) return {"(if " + b.code + " then 1231 else 1237)", true};
            return {"merge(1231, 1237, " + b.code + ")", true};
        }
        if (owner == "java.util.Objects" && c.args.size() == 1 && name == "hashCode") {
            const ir::TypeP t = c.args[0]->type;
            if (is_string(t)) {
                strhash_ = true;
                return {"cb_strhash(" + expr(c.args[0]).code + ")", true};
            }
            if (prim_of(t) != nullptr && prim_of(t)->prim == ir::Prim::I32) return expr(c.args[0]);
        }
        if (owner == "java.util.Objects" && c.args.size() == 2 && name == "equals" && is_string(c.args[0]->type)) {
            const Ex o = expr(c.args[0]), r = expr(c.args[1]);
            if (zig()) return {"std.mem.eql(u8, " + o.code + ", " + r.code + ")", true};
            return {"(" + o.at() + (fortran() ? " == " : " = ") + r.at() + ")", true};
        }
        if (owner == "java.util.Objects" && c.args.size() == 2 && name == "equals" && prim_of(c.args[0]->type) != nullptr) {
            const Ex o = expr(c.args[0]), r = expr(c.args[1]);
            return {"(" + o.at() + (ada() ? " = " : " == ") + r.at() + ")", true};
        }
        if (owner.starts_with("System.") || owner.starts_with("java.")) decline("the library member " + owner + "." + name + " has no form here (" + where_ + ")");
        if (!c.sym->is_static && cls_of(owner) != nullptr) return method_call(c, owner, name);
        if (c.target != nullptr && !ir::is<ir::TypeName>(c.target)) decline("a call on an object (" + where_ + ")");
        std::string args;
        for (std::size_t i = 0; i < c.args.size(); ++i) args += (i ? ", " : "") + arg_value(c.args[i], c.sym, i).code;
        const auto sn = static_call_names_.find(owner + "|" + name + "|" + std::to_string(c.args.size()));
        const std::string callee = sn != static_call_names_.end() ? sn->second : fn_name(name);
        if (ada() && c.args.empty()) return {callee, true};
        return {callee + "(" + args + ")", true};
    }

    std::string fortran_pdecl(const ir::TypeP& type, const std::string& n) const {
        return is_array(type) ? ty(type) + " :: " + vn(type, n) : is_string(type) ? "character(len=*) :: " + n : cls_of_type(type) != nullptr ? ty(type) + " :: " + n : ty(type) + ", value :: " + n;
    }
    void field_inits(const Cls& c) {
        for (const ir::FieldDecl* f : c.fields) {
            if (f->init == nullptr) continue;
            where_ = f->sym->name;
            self_used_ = true;
            const ir::TypeP type = f->type ? f->type : f->sym->type;
            const bool ref = fortran() && (is_array(type) || cls_of_type(type) != nullptr);
            emit(std::string(ada() ? "Self." : fortran() ? "self%" : "self.") + field_member(c.q, f->sym->name) + (ada() ? " := " : ref ? " => " : " = ") + coerce(expr(f->init), f->init->type, type).code + ";");
        }
    }
    std::string param_list(const ir::MethodDecl& md, bool names_only, const char* first) {
        std::string out = first;
        for (std::size_t i = 0; i < md.params.size(); ++i) {
            const auto* p = ir::get<ir::Param>(md.params[i]);
            const ir::TypeP type = p->type ? p->type : p->sym->type;
            if (!out.empty()) out += ", ";
            out += names_only ? "p" + std::to_string(i) : "p" + std::to_string(i) + ": " + ty(type);
        }
        return out;
    }
    // the records, constructors, methods, dispatchers and type tests of the program's classes (Zig)
    std::string class_types_;   // the records, written where the types go (Ada)
    std::string class_code() {
        if (ada()) return class_code_ada();
        if (fortran()) return class_code_fortran();
        if (!zig()) return "";
        std::string out;
        std::vector<std::string> done;
        for (const std::string& q : class_order_) {
            const Cls& c = classes_.at(q);
            if (!c.object || c.root != q) continue;   // (a record per family)
            std::vector<const Cls*> all;
            family(q, all);
            std::string tags;
            for (const Cls* k : all)
                if (!k->iface) tags += (tags.empty() ? "" : ", ") + k->san;
            if (!c.value) out += "const Tag_" + c.san + " = enum { " + tags + " };\n";
            out += "const " + obj_type(c) + " = struct {\n" + (c.value ? "" : "    tag: Tag_" + c.san + ",\n");
            for (const Cls* k : all) {
                if (k->enumeration) out += "    " + field_member(k->q, "cb_name") + ": []const u8 = \"\",\n    " + field_member(k->q, "cb_ordinal") + ": i32 = 0,\n";
                for (const ir::FieldDecl* f : k->fields) {
                    where_ = k->q + "." + f->sym->name;
                    const ir::TypeP type = f->type ? f->type : f->sym->type;
                    const std::string dflt = is_string(type) ? "\"\"" : is_array(type) || cls_of_type(type) != nullptr ? "undefined" : prim_of(type)->prim == ir::Prim::Bool ? "false" : "0";
                    out += "    " + field_member(k->q, f->sym->name) + ": " + ty(type) + " = " + dflt + ",\n";
                }
            }
            out += "};\n\n";
        }
        for (const std::string& q : class_order_) {
            const Cls& c = classes_.at(q);
            if (!c.object) continue;
            self_class_ = q;
            self_type_ = "*" + obj_type(c);
            const std::string rec = obj_type(c);
            const bool value = c.value;
            const std::size_t count = c.iface ? 0 : c.ctors.empty() ? 1 : c.ctors.size();
            for (std::size_t i = 0; i < count; ++i) {
                const std::string init = c.san + "_init" + std::to_string(i);
                std::string params;
                if (c.ctors.empty()) {   // (no constructor declared: the base's, then the initialisers)
                    names_.clear();
                    used_.clear();
                    decls_.clear();
                    out_.clear();
                    depth_ = 1;
                    self_used_ = false;
                    where_ = q;
                    if (!c.base.empty()) {
                        const Cls& b = classes_.at(c.base);
                        self_used_ = true;
                        line(b.san + "_init" + std::to_string(ctor_index(b, 0)) + "(self);");
                    }
                    field_inits(c);
                    out += "fn " + init + "(self: " + self_type_ + ") void {\n" + (self_used_ ? "" : "    _ = self;\n") + out_ + "}\n\n";
                } else {
                    const ir::MethodDecl& md = *c.ctors[i];
                    name_override_ = init;
                    is_ctor_ = true;
                    out += procedure(md, false);
                    is_ctor_ = false;
                    name_override_.clear();
                    params = param_list(md, false, "");
                }
                const std::size_t arity = c.ctors.empty() ? 0 : c.ctors[i]->params.size();
                std::string pnames = "o";
                for (std::size_t k = 0; k < arity; ++k) pnames += ", p" + std::to_string(k);
                if (value) {
                    std::string vnames = "&o";
                    for (std::size_t k = 0; k < arity; ++k) vnames += ", p" + std::to_string(k);
                    out += "fn " + c.san + "_new" + std::to_string(i) + "(" + params + ") " + rec + " {\n    var o = " + rec + "{};\n    " + init + "(" + vnames + ");\n    return o;\n}\n\n";
                } else {
                    out += "fn " + c.san + "_new" + std::to_string(i) + "(" + params + ") " + self_type_ + " {\n    const o = std.heap.page_allocator.create(" + rec + ") catch unreachable;\n    o.* = .{ .tag = ." + c.san + " };\n    " + init + "(" + pnames + ");\n    return o;\n}\n\n";
                }
            }
            for (const ir::MethodDecl* m : c.methods) {
                const bool has_body = std::holds_alternative<ir::Node*>(m->body) ? std::get<ir::Node*>(m->body) != nullptr : !std::get<std::vector<ir::Node*>>(m->body).empty();
                if (!has_body) continue;
                name_override_ = c.san + "_" + mangle(m->name.value_or(""));
                out += procedure(*m, false);
                name_override_.clear();
            }
        }
        self_type_.clear();
        self_class_.clear();
        // the functions that switch on the tag
        for (const std::string& d : dispatchers_) {
            const std::size_t a = d.find('|'), b = d.rfind('|');
            const std::string sq = d.substr(0, a), name = d.substr(a + 1, b - a - 1);
            const std::size_t arity = std::stoul(d.substr(b + 1));
            const Cls& sc = classes_.at(sq);
            const ir::MethodDecl* decl = find_decl(sc, name, arity);
            if (decl == nullptr) decline("a call of " + name + " that no class of the program declares");
            where_ = name;
            std::map<std::string, std::string> arms;   // implementing class -> its tags
            std::vector<const Cls*> all;
            descendants(sq, all);
            std::size_t covered = 0;
            for (const Cls* k : all) {
                const Cls* o = nullptr;
                if (find_impl(*k, name, arity, &o) == nullptr) continue;
                arms[o->san] += (arms[o->san].empty() ? "." : ", .") + k->san;
                ++covered;
            }
            std::string args = "self";
            for (std::size_t i = 0; i < arity; ++i) args += ", p" + std::to_string(i);
            out += "fn Dsp_" + sc.san + "_" + mangle(name) + "(" + param_list(*decl, false, ("self: *" + obj_type(sc)).c_str()) + ") " + (is_void(decl->ret) ? "void" : ty(decl->ret)) + " {\n    return switch (self.tag) {\n";
            for (const auto& [impl, tags] : arms) out += "        " + tags + " => " + impl + "_" + mangle(name) + "(" + args + "),\n";
            if (covered != all.size()) out += "        else => unreachable,\n";
            out += "    };\n}\n\n";
        }
        for (const std::string& q : tests_) {
            const Cls& c = classes_.at(q);
            std::vector<const Cls*> all, root;
            descendants(q, all);
            family(c.root, root);
            root.erase(std::remove_if(root.begin(), root.end(), [](const Cls* k) { return k->iface; }), root.end());
            std::string tags;
            for (const Cls* k : all) tags += (tags.empty() ? "." : ", .") + k->san;
            out += "fn is_" + c.san + "(o: *" + obj_type(c) + ") bool {\n    return switch (o.tag) {\n        " + tags + " => true,\n" + (all.size() == root.size() ? "" : "        else => false,\n") + "    };\n}\n\n";
        }
        return out;
    }

    std::string ada_param_list(const ir::MethodDecl& md, const char* first) {
        std::string out = first;
        for (std::size_t i = 0; i < md.params.size(); ++i) {
            const auto* p = ir::get<ir::Param>(md.params[i]);
            const ir::TypeP type = p->type ? p->type : p->sym->type;
            if (!out.empty()) out += "; ";
            out += "P" + std::to_string(i) + " : " + ty(type);
        }
        return out;
    }
    std::string class_code_fortran() {
        std::string out;
        int tag = 0;
        std::string tags_text;
        for (const std::string& q : class_order_)
            if (classes_.at(q).object && !classes_.at(q).iface) tags_text += "    integer, parameter :: Tag_" + classes_.at(q).san + " = " + std::to_string(++tag) + "\n";
        class_types_ = tags_text;
        for (const std::string& q : class_order_) {
            const Cls& c = classes_.at(q);
            if (!c.object || c.root != q) continue;
            std::vector<const Cls*> all;
            family(q, all);
            class_types_ += "    type :: " + obj_type(c) + "\n        integer :: cb_tag = 0\n";
            for (const Cls* k : all) {
                if (k->enumeration) class_types_ += "        character(len=:), allocatable :: " + field_member(k->q, "cb_name") + "\n        integer(4) :: " + field_member(k->q, "cb_ordinal") + " = 0\n";
                for (const ir::FieldDecl* f : k->fields) {
                    where_ = k->q + "." + f->sym->name;
                    const ir::TypeP type = f->type ? f->type : f->sym->type;
                    const std::string nm = field_member(k->q, f->sym->name);
                    if (is_string(type)) class_types_ += "        character(len=:), allocatable :: " + nm + "\n";
                    else if (is_array(type)) class_types_ += "        " + ty(type) + " :: " + nm + "(:) => null()\n";
                    else if (cls_of_type(type) != nullptr) class_types_ += "        " + ty(type) + " :: " + nm + " => null()\n";
                    else class_types_ += "        " + ty(type) + " :: " + nm + " = " + (prim_of(type)->prim == ir::Prim::Bool ? ".false." : "0") + "\n";
                }
            }
            class_types_ += "    end type " + obj_type(c) + "\n";
        }
        for (const std::string& q : class_order_) {
            const Cls& c = classes_.at(q);
            if (!c.object) continue;
            self_class_ = q;
            self_type_ = class_ref(c);
            const std::size_t count = c.iface ? 0 : c.ctors.empty() ? 1 : c.ctors.size();
            std::vector<const Cls*> all;
            descendants(c.root, all);
            for (std::size_t i = 0; i < count; ++i) {
                const std::string init = c.san + "_init" + std::to_string(i);
                std::string pnames, pdecls;
                if (c.ctors.empty()) {
                    names_.clear();
                    used_.clear();
                    decls_.clear();
                    out_.clear();
                    depth_ = 2;
                    where_ = q;
                    if (!c.base.empty()) {
                        const Cls& b = classes_.at(c.base);
                        emit(call_stmt(true, b.san + "_init" + std::to_string(ctor_index(b, 0)) + "(self)"));
                    }
                    field_inits(c);
                    out += "    recursive subroutine " + init + "(self)\n        " + self_type_ + " :: self\n" + out_ + "    end subroutine " + init + "\n\n";
                } else {
                    const ir::MethodDecl& md = *c.ctors[i];
                    name_override_ = init;
                    is_ctor_ = true;
                    out += procedure(md, false);
                    is_ctor_ = false;
                    name_override_.clear();
                    for (std::size_t k = 0; k < md.params.size(); ++k) {
                        const auto* pp = ir::get<ir::Param>(md.params[k]);
                        pnames += (k ? ", p" : "p") + std::to_string(k);
                        pdecls += "        " + fortran_pdecl(pp->type ? pp->type : pp->sym->type, "p" + std::to_string(k)) + "\n";
                    }
                }
                const std::string nm = c.san + "_new" + std::to_string(i);
                out += "    recursive function " + nm + "(" + pnames + ") result(r_)\n" + pdecls + "        " + self_type_ + " :: r_\n        allocate(r_)\n        r_%cb_tag = Tag_" + c.san + "\n";
                for (const Cls* k : all) {
                    if (k->enumeration) out += "        r_%" + field_member(k->q, "cb_name") + " = ''\n";
                    for (const ir::FieldDecl* f : k->fields)
                        if (is_string(f->type ? f->type : f->sym->type)) out += "        r_%" + field_member(k->q, f->sym->name) + " = ''\n";
                }
                out += "        call " + init + "(r_" + (pnames.empty() ? "" : ", " + pnames) + ")\n    end function " + nm + "\n\n";
            }
            for (const ir::MethodDecl* m : c.methods) {
                const bool has_body = std::holds_alternative<ir::Node*>(m->body) ? std::get<ir::Node*>(m->body) != nullptr : !std::get<std::vector<ir::Node*>>(m->body).empty();
                if (!has_body) continue;
                name_override_ = c.san + "_" + mangle(m->name.value_or(""));
                out += procedure(*m, false);
                name_override_.clear();
            }
        }
        self_type_.clear();
        self_class_.clear();
        for (const std::string& d : dispatchers_) {
            const std::size_t a = d.find('|'), b = d.rfind('|');
            const std::string sq = d.substr(0, a), name = d.substr(a + 1, b - a - 1);
            const std::size_t arity = std::stoul(d.substr(b + 1));
            const Cls& sc = classes_.at(sq);
            const ir::MethodDecl* decl = find_decl(sc, name, arity);
            if (decl == nullptr) decline("a call of " + name + " that no class of the program declares");
            where_ = name;
            const bool fn = !is_void(decl->ret);
            std::map<std::string, std::string> arms;
            std::vector<const Cls*> all;
            descendants(sq, all);
            std::size_t covered = 0;
            for (const Cls* k : all) {
                const Cls* o = nullptr;
                if (find_impl(*k, name, arity, &o) == nullptr) continue;
                arms[o->san] += (arms[o->san].empty() ? "" : ", ") + std::string("Tag_") + k->san;
                ++covered;
            }
            std::string args = "self", pn = "self";
            std::string pd = "        " + class_ref(sc) + " :: self\n";
            for (std::size_t i = 0; i < arity; ++i) {
                const auto* pp = ir::get<ir::Param>(decl->params[i]);
                args += ", p" + std::to_string(i);
                pn += ", p" + std::to_string(i);
                pd += "        " + fortran_pdecl(pp->type ? pp->type : pp->sym->type, "p" + std::to_string(i)) + "\n";
            }
            const std::string nm = "Dsp_" + sc.san + "_" + mangle(name);
            const bool refret = fn && (is_array(decl->ret) || cls_of_type(decl->ret) != nullptr);
            out += "    recursive " + std::string(fn ? "function " : "subroutine ") + nm + "(" + pn + ")" + (fn ? " result(r_)" : "") + "\n" + pd;
            if (fn) out += "        " + ty(decl->ret) + " :: " + vn(decl->ret, "r_") + "\n";
            out += "        select case (self%cb_tag)\n";
            for (const auto& [impl, tags] : arms) {
                const std::string callee = impl + "_" + mangle(name) + "(" + args + ")";
                out += "        case (" + tags + ")\n            " + (fn ? std::string("r_ ") + (refret ? "=> " : "= ") + callee : "call " + callee) + "\n";
            }
            if (covered != all.size()) out += "        case default\n            error stop\n";
            out += "        end select\n    end " + std::string(fn ? "function " : "subroutine ") + nm + "\n\n";
        }
        for (const std::string& q : tests_) {
            const Cls& c = classes_.at(q);
            std::vector<const Cls*> all;
            descendants(q, all);
            std::string cond;
            for (const Cls* k : all) cond += (cond.empty() ? "" : " .or. ") + std::string("(o%cb_tag == Tag_") + k->san + ")";
            out += "    recursive function is_" + c.san + "(o) result(r_)\n        " + class_ref(c) + " :: o\n        logical :: r_\n        r_ = " + cond + "\n    end function is_" + c.san + "\n\n";
        }
        return out;
    }
    std::string class_code_ada() {
        std::string out;
        for (const std::string& q : class_order_) {
            const Cls& c = classes_.at(q);
            if (!c.object || c.root != q) continue;
            if (c.value) {   // a struct is a record held by value: Ada copies it on assignment
                class_types_ += "    type " + c.san + " is record\n";
                for (const ir::FieldDecl* f : c.fields) {
                    where_ = c.q + "." + f->sym->name;
                    const ir::TypeP type = f->type ? f->type : f->sym->type;
                    const bool own = cls_of_type(type) != nullptr && cls_of_type(type)->value;
                    const std::string dflt = own ? "" : is_string(type) ? " := Null_Unbounded_String" : is_array(type) || cls_of_type(type) != nullptr ? " := null" : prim_of(type)->prim == ir::Prim::Bool ? " := False" : is_float(type) ? " := 0.0" : " := 0";
                    class_types_ += "        " + field_member(c.q, f->sym->name) + " : " + ty(type) + dflt + ";\n";
                }
                if (c.fields.empty()) class_types_ += "        Cb_Unused : Boolean := False;\n";
                class_types_ += "    end record;\n";
                continue;
            }
            std::vector<const Cls*> all;
            family(q, all);
            std::string tags;
            for (const Cls* k : all)
                if (!k->iface) tags += (tags.empty() ? "" : ", ") + k->san;
            class_types_ += "    type Tag_" + c.san + " is (" + tags + ");\n    type Obj_" + c.san + ";\n    type Ref_" + c.san + " is access Obj_" + c.san + ";\n    type Obj_" + c.san + " is record\n        Cb_Tag : Tag_" + c.san + ";\n";
            for (const Cls* k : all) {
                if (k->enumeration) class_types_ += "        " + field_member(k->q, "cb_name") + " : Unbounded_String := Null_Unbounded_String;\n        " + field_member(k->q, "cb_ordinal") + " : Integer := 0;\n";
                for (const ir::FieldDecl* f : k->fields) {
                    where_ = k->q + "." + f->sym->name;
                    const ir::TypeP type = f->type ? f->type : f->sym->type;
                    const std::string dflt = is_string(type) ? "Null_Unbounded_String" : is_array(type) || cls_of_type(type) != nullptr ? "null" : prim_of(type)->prim == ir::Prim::Bool ? "False" : is_float(type) ? "0.0" : "0";
                    class_types_ += "        " + field_member(k->q, f->sym->name) + " : " + ty(type) + (cls_of_type(type) != nullptr && cls_of_type(type)->value ? std::string() : " := " + dflt) + ";\n";
                }
            }
            class_types_ += "    end record;\n";
        }
        for (const std::string& q : class_order_) {
            const Cls& c = classes_.at(q);
            if (!c.object) continue;
            self_class_ = q;
            self_type_ = c.value ? "in out " + c.san : class_ref(c);
            const std::size_t count = c.iface ? 0 : c.ctors.empty() ? 1 : c.ctors.size();
            for (std::size_t i = 0; i < count; ++i) {
                const std::string init = c.san + "_init" + std::to_string(i);
                std::string params;
                if (c.ctors.empty()) {
                    names_.clear();
                    used_.clear();
                    decls_.clear();
                    out_.clear();
                    depth_ = 2;
                    where_ = q;
                    if (!c.base.empty()) {
                        const Cls& b = classes_.at(c.base);
                        line(b.san + "_init" + std::to_string(ctor_index(b, 0)) + " (Self);");
                    }
                    field_inits(c);
                    if (out_.empty()) line("null;");
                    const std::string sg = "procedure " + init + " (Self : " + self_type_ + ")";
                    specs_.push_back(sg);
                    out += "    " + sg + " is\n    begin\n" + out_ + "    end " + init + ";\n\n";
                } else {
                    const ir::MethodDecl& md = *c.ctors[i];
                    name_override_ = init;
                    is_ctor_ = true;
                    out += procedure(md, false);
                    is_ctor_ = false;
                    name_override_.clear();
                    params = ada_param_list(md, "");
                }
                const std::size_t arity = c.ctors.empty() ? 0 : c.ctors[i]->params.size();
                std::string pnames = "O";
                for (std::size_t k = 0; k < arity; ++k) pnames += ", P" + std::to_string(k);
                const std::string nm = c.san + "_new" + std::to_string(i);
                if (c.value) {
                    const std::string vsg = "function " + nm + (params.empty() ? "" : " (" + params + ")") + " return " + c.san;
                    specs_.push_back(vsg);
                    out += "    " + vsg + " is\n        O : " + c.san + ";\n    begin\n        " + init + " (" + pnames + ");\n        return O;\n    end " + nm + ";\n\n";
                    continue;
                }
                const std::string sg = "function " + nm + (params.empty() ? "" : " (" + params + ")") + " return " + self_type_;
                specs_.push_back(sg);
                out += "    " + sg + " is\n        O : constant " + self_type_ + " := new Obj_" + classes_.at(c.root).san + "'(Cb_Tag => " + c.san + ", others => <>);\n    begin\n        " + init + " (" + pnames + ");\n        return O;\n    end " + nm + ";\n\n";
            }
            for (const ir::MethodDecl* m : c.methods) {
                const bool has_body = std::holds_alternative<ir::Node*>(m->body) ? std::get<ir::Node*>(m->body) != nullptr : !std::get<std::vector<ir::Node*>>(m->body).empty();
                if (!has_body) continue;
                name_override_ = c.san + "_" + mangle(m->name.value_or(""));
                out += procedure(*m, false);
                name_override_.clear();
            }
        }
        self_type_.clear();
        self_class_.clear();
        for (const std::string& d : dispatchers_) {
            const std::size_t a = d.find('|'), b = d.rfind('|');
            const std::string sq = d.substr(0, a), name = d.substr(a + 1, b - a - 1);
            const std::size_t arity = std::stoul(d.substr(b + 1));
            const Cls& sc = classes_.at(sq);
            const ir::MethodDecl* decl = find_decl(sc, name, arity);
            if (decl == nullptr) decline("a call of " + name + " that no class of the program declares");
            where_ = name;
            const bool fn = !is_void(decl->ret);
            std::map<std::string, std::string> arms;
            std::vector<const Cls*> all;
            descendants(sq, all);
            std::size_t covered = 0;
            for (const Cls* k : all) {
                const Cls* o = nullptr;
                if (find_impl(*k, name, arity, &o) == nullptr) continue;
                arms[o->san] += (arms[o->san].empty() ? "" : " | ") + k->san;
                ++covered;
            }
            std::string args = "Self";
            for (std::size_t i = 0; i < arity; ++i) args += ", P" + std::to_string(i);
            const std::string nm = "Dsp_" + sc.san + "_" + mangle(name);
            const std::string sg = std::string(fn ? "function " : "procedure ") + nm + " (" + ada_param_list(*decl, ("Self : " + class_ref(sc)).c_str()) + ")" + (fn ? " return " + ty(decl->ret) : "");
            specs_.push_back(sg);
            out += "    " + sg + " is\n    begin\n        case Self.Cb_Tag is\n";
            for (const auto& [impl, tags] : arms) out += "            when " + tags + " => " + (fn ? "return " : "") + impl + "_" + mangle(name) + " (" + args + ");\n";
            if (covered != all.size()) out += "            when others => raise Program_Error;\n";
            out += "        end case;\n    end " + nm + ";\n\n";
        }
        for (const std::string& q : tests_) {
            const Cls& c = classes_.at(q);
            std::vector<const Cls*> all;
            descendants(q, all);
            std::string tags;
            for (const Cls* k : all) tags += (tags.empty() ? "" : " | ") + k->san;
            const std::string sg = "function Is_" + c.san + " (O : " + class_ref(c) + ") return Boolean";
            specs_.push_back(sg);
            out += "    " + sg + " is\n    begin\n        return O.Cb_Tag in " + tags + ";\n    end Is_" + c.san + ";\n\n";
        }
        return out;
    }

    // a call of an instance method: direct where one implementation can be reached, else through the function that switches on the tag
    Ex method_call(const ir::Call& c, const std::string& owner, const std::string& name) {
        const Cls* recv_class = nullptr;
        std::string recv = ada() ? "Self" : "self";
        const bool super = c.target != nullptr && ir::is<ir::Super>(c.target);
        if (c.target == nullptr || ir::is<ir::This>(c.target) || super) {
            if (self_type_.empty()) decline("a call of an instance method outside a class (" + where_ + ")");
            self_used_ = true;
            recv_class = cls_of(self_class_);
        } else {
            recv_class = cls_of_type(c.target->type);
            if (ada() && recv_class != nullptr && recv_class->value && !variable(c.target)) decline("a method called on a struct that is not a variable (" + where_ + ")");
            recv = recv_class != nullptr && recv_class->value && zig() ? "&" + expr(c.target).at() : expr(c.target).code;
        }
        if (recv_class == nullptr) decline("a call on an object of a type with no form here (" + where_ + ")");
        (void)owner;
        std::string args = recv;
        for (std::size_t i = 0; i < c.args.size(); ++i) args += ", " + arg_value(c.args[i], c.sym, i).code;
        if (!super) return dispatch(*recv_class, name, c.args.size(), args);
        const Cls* impl_owner = nullptr;
        if (super) {
            const Cls* base = &classes_.at(recv_class->base.empty() ? recv_class->q : recv_class->base);
            const ir::MethodDecl* m = find_impl(*base, name, c.args.size(), &impl_owner);
            if (m == nullptr) decline("a call of an abstract method through super (" + where_ + ")");
            return {impl_owner->san + "_" + mangle(name) + "(" + args + ")", true};
        }
        return {impl_owner->san + "_" + mangle(name) + "(" + args + ")", true};
    }
    // a call of `name` on an object of `recv_class` with the arguments written (the receiver first): direct where one implementation can be reached
    Ex dispatch(const Cls& recv_class, const std::string& name, std::size_t arity, const std::string& args) {
        const Cls* impl_owner = nullptr;
        std::vector<const Cls*> all;
        descendants(recv_class.q, all);
        std::set<const ir::MethodDecl*> impls;
        for (const Cls* k : all) {
            const Cls* o = nullptr;
            impls.insert(find_impl(*k, name, arity, &o));
        }
        if (impls.size() == 1 && *impls.begin() != nullptr) {
            find_impl(recv_class, name, arity, &impl_owner);
            return {impl_owner->san + "_" + mangle(name) + "(" + args + ")", true};
        }
        dispatchers_.insert(recv_class.q + "|" + name + "|" + std::to_string(arity));
        return {"Dsp_" + recv_class.san + "_" + mangle(name) + "(" + args + ")", true};
    }

    // ---- text
    struct Piece {
        bool lit = false;
        std::string text;
        Ex ex;
        bool boolean = false;
        bool wide = false;
        bool flt = false;   // a floating-point number already written as text (Ada: a String)
        bool chr = false;   // a character: its code is written as the character
        bool str = false;   // a string value (a variable, a call), not a literal
    };
    void pieces(ir::Node* n, std::vector<Piece>& out) {
        if (const auto* p = ir::get<ir::Paren>(n)) return pieces(p->x, out);
        if (const auto* c = ir::get<ir::Concat>(n)) {
            for (ir::Node* x : c->parts) pieces(x, out);
            return;
        }
        if (const auto* b = ir::get<ir::Binary>(n); b != nullptr && b->op == "+" && is_string(n->type)) {
            pieces(b->left, out);
            pieces(b->right, out);
            return;
        }
        if (const auto* l = ir::get<ir::Lit>(n); l != nullptr && std::holds_alternative<std::string>(l->value)) {
            Piece p;
            p.lit = true;
            p.text = std::get<std::string>(l->value);
            for (const unsigned char ch : p.text)
                if (ch >= 0x80) decline("text that is not ASCII (" + where_ + ")");
            out.push_back(p);
            return;
        }
        if (is_string(n->type)) {
            Piece sp;
            sp.str = true;
            sp.ex = expr(n);
            out.push_back(sp);
            return;
        }
        const auto* pr = prim_of(n->type);
        if (const Cls* en = enum_of(n->type)) {
            if (find_decl(*en, "toString", 0) != nullptr) decline("an enumeration with its own toString (" + where_ + ")");
            Piece ep;
            ep.str = true;
            ep.ex = {member_of(expr(n), en->q, "cb_name"), true};
            out.push_back(ep);
            return;
        }
        if (pr == nullptr) {   // an object of the program: its toString
            const Cls* oc = cls_of_type(n->type);
            if (oc != nullptr && !oc->value && find_decl(*oc, "toString", 0) != nullptr) {
                Piece op;
                op.str = true;
                op.ex = dispatch(*oc, "toString", 0, expr(n).code);
                out.push_back(op);
                return;
            }
            decline("a value of that type in text (" + where_ + ")");
        }
        if ((pr->prim == ir::Prim::F32 || pr->prim == ir::Prim::F64) && !floats_ok()) decline("a floating-point number in text (" + where_ + ")");
        if (pr->prim == ir::Prim::F32 || pr->prim == ir::Prim::F64) {
            zig_float_text_ = true;
            Piece fp;
            if (ada()) {
                ada_float_ = true;
                fp.flt = true;
                fp.ex = {"Cb_Jfloat (Long_Float (" + expr(n).code + "), " + (pr->prim == ir::Prim::F32 ? "True" : "False") + ")", true};
                out.push_back(fp);
                return;
            }
            fp.str = true;
            if (fortran()) {
                fort_float_text_ = true;
                fp.ex = {"cb_jfloat(real(" + expr(n).code + ", 8), " + (pr->prim == ir::Prim::F32 ? ".true." : ".false.") + ")", true};
                out.push_back(fp);
                return;
            }
            fp.ex = {"cb_jfloat(" + expr(n).code + ")", true};
            out.push_back(fp);
            return;
        }
        const bool chr = is_char_type(n->type, lang_);
        if (is_unsigned(pr->prim) && !zig() && !chr) decline("an unsigned integer (" + where_ + ")");
        Piece p;
        p.chr = chr;
        p.ex = expr(n);
        p.boolean = pr->prim == ir::Prim::Bool;
        p.wide = bits_of(pr->prim) == 64;
        p.text = ty(n->type);
        out.push_back(p);
    }
    std::string quoted(const std::string& s, char q) const {   // a literal as one or more quoted runs joined with the dialect's control-character form
        std::string out, run;
        const std::string cat = fortran() ? " // " : " & ";
        const auto flush = [&] {
            if (!run.empty()) out += (out.empty() ? "" : cat) + std::string(1, q) + run + std::string(1, q);
            run.clear();
        };
        for (const unsigned char c : s) {
            if (c == static_cast<unsigned char>(q)) run += std::string(2, q);
            else if (c >= 0x20 && c != 0x7f) run += static_cast<char>(c);
            else {
                flush();
                out += (out.empty() ? "" : cat) + (fortran() ? "achar(" + std::to_string(c) + ")" : "Character'Val (" + std::to_string(c) + ")");
            }
        }
        flush();
        return out.empty() ? std::string(2, q) : out;
    }
    std::string print_text(const std::vector<Piece>& ps, bool newline) {
        if (fortran()) {
            std::string t;
            for (const Piece& p : ps) {
                std::string item;
                if (p.lit) item = quoted(p.text, '\'');
                else if (p.str) item = p.ex.code;
                else if (p.chr) item = "achar(" + p.ex.code + ")";
                else if (p.boolean) item = lang_ == "csharp" ? "trim(merge('True ', 'False', " + p.ex.code + "))" : "trim(merge('true ', 'false', " + p.ex.code + "))";
                else item = "cb_i(int(" + p.ex.code + ", 8))";
                t += (t.empty() ? "" : " // ") + item;
            }
            if (t.empty()) t = "''";
            return std::string("write(*, '(A)'") + (newline ? "" : ", advance='no'") + ") " + t;
        }
        if (ada()) {
            std::string t;
            for (const Piece& p : ps) {
                std::string item;
                if (p.lit) item = quoted(p.text, '"');
                else if (p.str) item = "To_String (" + p.ex.code + ")";
                else if (p.flt) item = p.ex.code;
                else if (p.chr) item = "Character'Val (" + p.ex.code + ")";
                else if (p.boolean) item = std::string("(if ") + p.ex.code + (lang_ == "csharp" ? " then \"True\" else \"False\")" : " then \"true\" else \"false\")");
                else item = "Img (Long_Long_Integer (" + p.ex.code + "))";
                t += (t.empty() ? "" : " & ") + item;
            }
            if (t.empty()) t = "\"\"";
            return std::string("Ada.Text_IO.") + (newline ? "Put_Line" : "Put") + " (" + t + ")";
        }
        std::string fmt, args;
        for (const Piece& p : ps) {
            if (p.lit) {
                for (const unsigned char c : p.text) {
                    if (c == '{') fmt += "{{";
                    else if (c == '}') fmt += "}}";
                    else if (c == '"') fmt += "\\\"";
                    else if (c == '\\') fmt += "\\\\";
                    else if (c == '\n') fmt += "\\n";
                    else if (c == '\r') fmt += "\\r";
                    else if (c == '\t') fmt += "\\t";
                    else if (c >= 0x20 && c != 0x7f) fmt += static_cast<char>(c);
                    else fmt += std::format("\\x{:02x}", c);
                }
            } else if (p.str) {
                fmt += "{s}";
                args += (args.empty() ? "" : ", ") + p.ex.code;
            } else if (p.chr) {
                fmt += "{u}";
                args += (args.empty() ? "" : ", ") + std::string("@as(u21, ") + p.ex.code + ")";
            } else if (p.boolean) {
                fmt += "{s}";
                args += (args.empty() ? "" : ", ") + std::string("if (") + p.ex.code + (lang_ == "csharp" ? ") \"True\" else \"False\"" : ") \"true\" else \"false\"");
            } else {
                fmt += "{d}";
                args += (args.empty() ? "" : ", ") + p.ex.code;
            }
        }
        if (newline) fmt += "\\n";
        return "std.debug.print(\"" + fmt + "\", .{" + args + "});";
    }
    // The pieces as one string value: Fortran joins with //, Ada makes an Unbounded_String, Zig formats into an allocation.
    Ex string_value(const std::vector<Piece>& ps) {
        if (fortran()) {
            std::string t;
            for (const Piece& p : ps) {
                std::string item;
                if (p.lit) item = quoted(p.text, '\'');
                else if (p.str) item = p.ex.code;
                else if (p.chr) item = "achar(" + p.ex.code + ")";
                else if (p.boolean) item = lang_ == "csharp" ? "trim(merge('True ', 'False', " + p.ex.code + "))" : "trim(merge('true ', 'false', " + p.ex.code + "))";
                else item = "cb_i(int(" + p.ex.code + ", 8))";
                t += (t.empty() ? "" : " // ") + item;
            }
            return {t.empty() ? "''" : t, ps.size() == 1};
        }
        if (ada()) {
            std::string t;
            for (const Piece& p : ps) {
                std::string item;
                if (p.lit) item = "To_Unbounded_String (" + quoted(p.text, '"') + ")";
                else if (p.str) item = p.ex.code;
                else if (p.flt) item = "To_Unbounded_String (" + p.ex.code + ")";
                else if (p.chr) item = "To_Unbounded_String (String'(1 => Character'Val (" + p.ex.code + ")))";
                else if (p.boolean) item = std::string("To_Unbounded_String (if ") + p.ex.code + (lang_ == "csharp" ? " then \"True\" else \"False\")" : " then \"true\" else \"false\")");
                else item = "To_Unbounded_String (Img (Long_Long_Integer (" + p.ex.code + ")))";
                t += (t.empty() ? "" : " & ") + item;
            }
            return {t.empty() ? "Null_Unbounded_String" : t, ps.size() == 1};
        }
        std::string text = print_text(ps, false);   // std.debug.print("fmt", .{args});
        const std::size_t open = text.find('"'), close = text.rfind("\", .{");
        const std::string fmt = text.substr(open, close - open + 1);
        std::string args = text.substr(close + 5);
        args = args.substr(0, args.rfind("});"));
        return {"(std.fmt.allocPrint(std.heap.page_allocator, " + fmt + ", .{" + args + "}) catch unreachable)", true};
    }
    Ex expr_of(ir::Node* n, const ir::Concat&) {
        std::vector<Piece> ps;
        pieces(n, ps);
        return string_value(ps);
    }
    bool print_call(ir::Node* x) {
        const auto* c = ir::get<ir::Call>(x);
        if (c == nullptr || !c->sym) return false;
        const std::string owner = c->sym->owner.value_or(""), name = c->sym->name;
        const bool j = owner == "java.io.PrintStream" && (name == "println" || name == "print");
        const bool s = owner == "System.Console" && (name == "WriteLine" || name == "Write");
        if (!j && !s) return false;
        if (c->args.size() > 1) decline("a formatted write (" + where_ + ")");
        std::vector<Piece> ps;
        if (!c->args.empty()) pieces(c->args[0], ps);
        const std::string t = print_text(ps, name == "println" || name == "WriteLine");
        line(zig() ? t : t + (ada() ? ";" : ""));
        return true;
    }

    // ---- statements
    std::string assign_text(const ir::Assign& a) {
        if (a.sym) decline("an operator the program defines (" + where_ + ")");
        if (a.overflow && *a.overflow == ir::Overflow::Trap) decline("checked arithmetic (" + where_ + ")");
        if (!ir::is<ir::Name>(a.target) && !ir::is<ir::Select>(a.target) && !ir::is<ir::Index>(a.target)) decline("an assignment to something that is not a variable (" + where_ + ")");
        if (is_string(a.target->type)) {
            if (a.op && *a.op != "+") decline("a string operator (" + where_ + ")");
            const Ex target = expr(a.target);
            Ex value;
            if (a.op) {
                std::vector<Piece> ps(1);
                ps[0].str = true;
                ps[0].ex = target;
                pieces(a.value, ps);
                value = string_value(ps);
            } else {
                value = expr(a.value);
            }
            return target.code + (zig() || fortran() ? " = " : " := ") + value.code + ";";
        }
        if ((is_array(a.target->type) || cls_of_type(a.target->type) != nullptr) && fortran()) return expr(a.target).code + " => " + expr(a.value).code;
        const Ex target = expr(a.target);
        Ex value = expr(a.value);
        if (a.op) {
            const std::string op = *a.op;
            if (op == "<<" || op == ">>" || op == ">>>") decline("a shift (" + where_ + ")");
            const auto* tp = prim_of(a.target->type);
            const bool bl = tp != nullptr && tp->prim == ir::Prim::Bool;
            if (floats_ok() && is_float(a.target->type)) {
                if (op != "+" && op != "-" && op != "*" && op != "/") decline("the operator " + op + "= on a floating-point number (" + where_ + ")");
                value = {target.code + " " + op + " " + coerce(value, a.value->type, a.target->type).at(), false};
                return target.code + (ada() ? " := " : " = ") + value.code + ";";
            }
            value = bl ? arith(op, target, value, true) : arith(op, target, coerce(value, a.value->type, a.target->type), false);
        } else {
            value = coerce(value, a.value->type, a.target->type);
        }
        return target.code + (zig() ? " = " : fortran() ? " = " : " := ") + value.code + ";";
    }
    std::string stmt_end(const std::string& s) const { return fortran() ? (s.empty() || s.back() != ';' ? s : s.substr(0, s.size() - 1)) : s; }
    void emit(const std::string& s) { line(stmt_end(s)); }

    void stmt(ir::Node* s) {
        if (s == nullptr) return;
        ir::visit(*s, [&](const auto& k) { stmt_of(s, k); });
    }
    template <class K> void stmt_of(ir::Node* n, const K&) { decline(std::string(ir::kind_name(*n)) + " has no form here (" + where_ + ")"); }
    void suite(const ir::Suite& su) {
        if (const auto* one = std::get_if<ir::Node*>(&su)) {
            if (*one != nullptr) stmt(*one);
        } else {
            for (ir::Node* x : std::get<std::vector<ir::Node*>>(su)) stmt(x);
        }
    }
    void body(const ir::Suite& su) {
        ++depth_;
        const std::size_t before = out_.size();
        suite(su);
        if (ada() && out_.size() == before) line("null;");
        --depth_;
    }
    void stmt_of(ir::Node*, const ir::Block& b) {
        for (ir::Node* x : b.stmts) stmt(x);
    }
    void stmt_of(ir::Node*, const ir::Empty&) {}
    void stmt_of(ir::Node*, const ir::Comment&) {}
    void stmt_of(ir::Node*, const ir::Local& l) {
        const std::string n = local(l.sym->name);
        const ir::TypeP type = l.type ? l.type : l.sym->type;
        const std::string t = ty(type);
        if (fortran() && is_array(type)) {
            const std::string decl = t + " :: " + vn(type, n);
            if (std::find(decls_.begin(), decls_.end(), decl) == decls_.end()) decls_.push_back(decl);
            if (const auto* na = l.init != nullptr ? ir::get<ir::NewArray>(l.init) : nullptr) make_array(n, *na);
            else if (l.init != nullptr) line(n + " => " + expr(l.init).code);
            return;
        }
        if (fortran() && cls_of_type(type) != nullptr) {
            const std::string decl = ty(type) + " :: " + n;
            if (std::find(decls_.begin(), decls_.end(), decl) == decls_.end()) decls_.push_back(decl);
            if (l.init != nullptr) line(n + " => " + expr(l.init).code);
            return;
        }
        const std::string init = l.init != nullptr ? coerce(expr(l.init), l.init->type, type).code : "";
        if (zig()) {
            line("var " + n + ": " + t + " = " + (l.init != nullptr ? init : is_string(type) ? "\"\"" : is_array(type) || cls_of_type(type) != nullptr ? "undefined" : prim_of(type)->prim == ir::Prim::Bool ? "false" : "0") + ";");
            line("_ = &" + n + ";");
            return;
        }
        const std::string decl = fortran() ? t + " :: " + n : n + " : " + t;
        if (std::find(decls_.begin(), decls_.end(), decl) == decls_.end()) decls_.push_back(decl);
        if (l.init != nullptr) line(n + (fortran() ? " = " : " := ") + init + (fortran() ? "" : ";"));
    }
    // Fortran: `allocate(a(0:n-1))` then the values, for `a = new T[n]` or `a = new T[] {...}`
    void make_array(const std::string& target, const ir::NewArray& na) {
        const bool objects = cls_of_type(na.elem) != nullptr;
        if (na.dims.size() > 1 || (prim_of(na.elem) == nullptr && !objects)) decline("an array of several dimensions or of objects (" + where_ + ")");
        const bool boolean = !objects && prim_of(na.elem)->prim == ir::Prim::Bool;
        if (na.init.empty()) {
            line("allocate(" + target + "(0:" + arith("-", expr(na.dims.at(0)), Ex{"1", true}, false).code + "))");
            if (!objects) line(target + " = " + (boolean ? ".false." : is_float(na.elem) ? "0.0" : "0"));
            return;
        }
        line("allocate(" + target + "(0:" + std::to_string(na.init.size() - 1) + "))");
        for (std::size_t k = 0; k < na.init.size(); ++k)
            line(target + "(" + std::to_string(k) + ")" + (objects ? "%p => " : " = ") + coerce(expr(na.init[k]), na.init[k]->type, na.elem).code);
    }
    void stmt_of(ir::Node*, const ir::ForEach& f) {
        const auto* v = ir::get<ir::Local>(f.var);
        if (const auto* gv = ir::get<ir::Call>(f.iterable); gv != nullptr && gv->sym && gv->sym->owner.value_or("") == "System.Enum" && gv->sym->name == "GetValues" && gv->args.size() == 1)
            if (const auto* cl = ir::get<ir::ClassLit>(gv->args[0]); cl != nullptr) f.iterable->type = ir::array_of(cl->of);   // (Enum.GetValues(typeof(T)): the array of the constants)
        if (v == nullptr || !is_array(f.iterable->type)) decline("a for-each over something that is not an array (" + where_ + ")");
        const std::string n = local(v->sym->name);
        const ir::TypeP et = v->type ? v->type : v->sym->type;
        const Ex a = expr(f.iterable);
        if (zig()) {
            line("for (" + a.code + ") |" + n + "| {");
            loops_.push_back({false, true});
            body(f.body);
            loops_.pop_back();
            line("}");
            return;
        }
        if (ada()) {
            line("for " + n + " of " + a.at() + ".all loop");
            loops_.push_back({false, false});
            body(f.body);
            loops_.pop_back();
            line("end loop;");
            return;
        }
        const std::string k = "cb_k" + std::to_string(blocks_++);
        decls_.push_back("integer(4) :: " + k);
        const std::string decl = ty(et) + " :: " + n;
        if (std::find(decls_.begin(), decls_.end(), decl) == decls_.end()) decls_.push_back(decl);
        line("do " + k + " = lbound(" + a.code + ", 1), ubound(" + a.code + ", 1)");
        ++depth_;
        line(n + (cls_of_type(et) != nullptr ? " => " : " = ") + a.code + "(" + k + ")" + (cls_of_type(et) != nullptr ? "%p" : ""));
        --depth_;
        loops_.push_back({false, true});
        body(f.body);
        loops_.pop_back();
        line("end do");
    }
    void stmt_of(ir::Node*, const ir::ExprStmt& e) {
        ir::Node* x = e.expr;
        if (const auto* a = ir::get<ir::Assign>(x); a != nullptr && fortran() && !a->op)
            if (const auto* na = ir::get<ir::NewArray>(a->value)) {
                make_array(expr(a->target).code, *na);
                return;
            }
        if (const auto* a = ir::get<ir::Assign>(x)) {
            hoist_ok_ = true;
            const std::string text = assign_text(*a);
            hoist_ok_ = false;
            emit(text);
            return;
        }
        if (const auto* u = ir::get<ir::Unary>(x); u != nullptr && (u->op == "++" || u->op == "--")) {
            const Ex t = expr(u->x);
            const std::string v = arith(u->op == "++" ? "+" : "-", t, Ex{"1", true}, false).code;
            emit(t.code + (fortran() ? " = " : zig() ? " = " : " := ") + v + (fortran() ? "" : ";"));
            return;
        }
        if (print_call(x)) return;
        if (ir::is<ir::Call>(x)) {
            const std::string c = expr(x).code;
            if (is_void(x->type)) {
                emit(fortran() ? "call " + c : c + ";");
            } else if (zig()) {
                line("_ = " + c + ";");
            } else {
                dummy_ = true;
                decls_.push_back(fortran() ? ty(x->type) + " :: cb_unused" : "Cb_Unused : " + ty(x->type));
                line(std::string("cb_unused ") + (fortran() ? "= " : ":= ") + c + (fortran() ? "" : ";"));
            }
            return;
        }
        decline(std::string(ir::kind_name(*x)) + " as a statement has no form here (" + where_ + ")");
    }
    void stmt_of(ir::Node*, const ir::If& i) {
        const std::string c = expr(i.cond).code;
        line(fortran() ? "if (" + c + ") then" : ada() ? "if " + c + " then" : "if (" + c + ") {");
        body(i.then);
        const bool has_else = std::holds_alternative<ir::Node*>(i.orelse) ? std::get<ir::Node*>(i.orelse) != nullptr : !std::get<std::vector<ir::Node*>>(i.orelse).empty();
        if (has_else) {
            line(zig() ? "} else {" : "else");
            body(i.orelse);
        }
        line(fortran() ? "end if" : ada() ? "end if;" : "}");
    }
    static bool has_continue(const ir::Suite& su) {
        std::vector<ir::Node*> roots;
        if (const auto* one = std::get_if<ir::Node*>(&su)) roots.push_back(*one);
        else roots = std::get<std::vector<ir::Node*>>(su);
        for (ir::Node* r : roots)
            if (r != nullptr)
                for (ir::Node* n : ir::walk(r))
                    if (ir::is<ir::Continue>(n)) return true;
        return false;
    }
    void loop_open(const std::string& cond, const std::string& update_zig) {
        if (fortran()) line("do while (" + cond + ")");
        else if (ada()) line("while " + cond + " loop");
        else line("while (" + cond + ")" + (update_zig.empty() ? "" : " : (" + update_zig + ")") + " {");
    }
    void loop_close() { line(fortran() ? "end do" : ada() ? "end loop;" : "}"); }
    void stmt_of(ir::Node*, const ir::While& w) {
        loop_open(expr(w.cond).code, "");
        loops_.push_back({false, !ada()});
        body(w.body);
        loops_.pop_back();
        loop_close();
    }
    void stmt_of(ir::Node*, const ir::DoWhile& w) {
        line(fortran() ? "do" : ada() ? "loop" : "while (true) {");
        loops_.push_back({false, false});
        body(w.body);
        loops_.pop_back();
        ++depth_;
        const std::string c = expr(w.cond).code;
        line(fortran() ? "if (.not. (" + c + ")) exit" : ada() ? "exit when not (" + c + ");" : "if (!(" + c + ")) break;");
        --depth_;
        loop_close();
    }
    void stmt_of(ir::Node*, const ir::For& f) {
        if (zig()) {
            line("{");
            ++depth_;
        }
        for (ir::Node* i : f.init) {
            if (ir::is<ir::Local>(i)) stmt(i);
            else {
                ir::ExprStmt es{i};
                stmt_of(nullptr, es);
            }
        }
        const std::string cond = f.cond ? expr(f.cond).code : (fortran() ? ".true." : ada() ? "True" : "true");
        std::string update_zig;
        const std::size_t before_updates = out_.size();
        if (zig()) {
            if (f.update.size() > 1) decline("a for loop with several updates (" + where_ + ")");
            if (f.update.size() == 1) {
                if (const auto* a = ir::get<ir::Assign>(f.update[0])) {
                    update_zig = assign_text(*a);
                    update_zig.pop_back();
                } else if (const auto* u = ir::get<ir::Unary>(f.update[0]); u != nullptr && (u->op == "++" || u->op == "--")) {
                    const Ex t = expr(u->x);
                    update_zig = t.code + " = " + arith(u->op == "++" ? "+" : "-", t, Ex{"1", true}, false).code;
                } else {
                    decline("a for loop update of that kind (" + where_ + ")");
                }
            }
        }
        (void)before_updates;
        loop_open(cond, update_zig);
        const bool cont = has_continue(f.body);
        if (cont && !zig()) decline("a loop that continues (" + where_ + "): the update would be skipped");
        loops_.push_back({false, true});
        body(f.body);
        if (!zig()) {
            ++depth_;
            for (ir::Node* u : f.update) {
                ir::ExprStmt es{u};
                stmt_of(nullptr, es);
            }
            --depth_;
        }
        loops_.pop_back();
        loop_close();
        if (zig()) {
            --depth_;
            line("}");
        }
    }
    void stmt_of(ir::Node*, const ir::Break& b) {
        if (b.label || b.value != nullptr) decline("a labelled break (" + where_ + ")");
        if (loops_.empty() || loops_.back().first) decline("a break that leaves a switch early (" + where_ + ")");
        line(fortran() ? "exit" : ada() ? "exit;" : "break;");
    }
    void stmt_of(ir::Node*, const ir::Continue& c) {
        if (c.label) decline("a labelled continue (" + where_ + ")");
        for (auto it = loops_.rbegin(); it != loops_.rend(); ++it) {
            if (it->first) continue;
            if (!it->second) decline("a continue (" + where_ + "): the loop cannot say it here");
            line(fortran() ? "cycle" : "continue;");
            return;
        }
        decline("a continue outside a loop (" + where_ + ")");
    }
    void stmt_of(ir::Node*, const ir::Return& r) {
        if (r.expr == nullptr) {
            line(fortran() ? "return" : "return;");
            return;
        }
        if (fortran()) {
            if (const auto* c = ir::get<ir::Cond>(r.expr)) {   // merge() evaluates both branches: a conditional return is an if
                line("if (" + expr(c->cond).code + ") then");
                line("    r_ = " + expr(c->then).code);
                line("    return");
                line("end if");
                line("r_ = " + expr(c->orelse).code);
                line("return");
                return;
            }
        }
        if (fortran()) {   // `return a || b` and `return a && b` where b has effects: Fortran evaluates both operands, so the first decides in an if
            const ir::Node* in = r.expr;
            while (const auto* pp = ir::get<ir::Paren>(in)) in = pp->x;
            if (const auto* b = ir::get<ir::Binary>(in); b != nullptr && (b->op == "&&" || b->op == "||") && !b->sym && !pure(b->right)) {
                const bool is_or = b->op == "||";
                line("if (" + std::string(is_or ? "" : ".not. ") + expr(b->left).at() + ") then");
                line(std::string("    r_ = ") + (is_or ? ".true." : ".false."));
                line("    return");
                line("end if");
                line("r_ = " + expr(b->right).code);
                line("return");
                return;
            }
        }
        const std::string v = coerce(expr(r.expr), r.expr->type, ret_).code;
        if (fortran()) {
            line(is_array(ret_) || cls_of_type(ret_) != nullptr ? "r_ => " + v : "r_ = " + v);
            line("return");
        } else {
            line("return " + v + ";");
        }
    }
    void stmt_of(ir::Node*, const ir::CtorCall& cc) {
        const Cls* target = cls_of(cc.sym ? cc.sym->owner.value_or("") : "");
        if (target == nullptr) return;   // (Object's)
        std::string args = ada() ? "Self" : "self";
        for (std::size_t i = 0; i < cc.args.size(); ++i) args += ", " + arg_value(cc.args[i], cc.sym, i).code;
        self_used_ = true;
        emit(call_stmt(fortran(), target->san + "_init" + std::to_string(ctor_index(*target, cc.args.size())) + "(" + args + ")"));
    }
    void stmt_of(ir::Node*, const ir::Goto&) { decline("a goto (" + where_ + "): the labels are not written"); }
    void stmt_of(ir::Node*, const ir::Labeled&) { decline("a label (" + where_ + ")"); }
    static bool ends(const ir::Node* s) {
        if (s == nullptr) return false;
        if (ir::is<ir::Return>(s) || ir::is<ir::Goto>(s) || ir::is<ir::Continue>(s)) return true;
        if (const auto* b = ir::get<ir::Block>(s)) return !b->stmts.empty() && ends(b->stmts.back());
        return false;
    }
    void stmt_of(ir::Node*, const ir::Switch& sw) {
        const auto* sp = prim_of(sw.expr->type);
        const Cls* en = enum_of(sw.expr->type);
        if (en == nullptr && (sp == nullptr || bits_of(sp->prim) == 0)) decline("a switch on something that is not an integer (" + where_ + ")");
        if (sw.lifted) decline("a switch over a nullable (" + where_ + ")");
        const std::string e = en != nullptr ? member_of(expr(sw.expr), en->q, "cb_ordinal") : expr(sw.expr).code;
        line(fortran() ? "select case (" + e + ")" : ada() ? "case " + e + " is" : "switch (" + e + ") {");
        loops_.push_back({true, false});
        std::vector<std::string> labels;
        bool pending_default = false, has_default = false;
        for (std::size_t ci = 0; ci < sw.cases.size(); ++ci) {
            const auto* c = ir::get<ir::Case>(sw.cases[ci]);
            for (ir::Node* l : c->labels) labels.push_back(en != nullptr ? std::to_string(enum_ordinal(*en, l)) : expr(l).code);
            for (const auto& [lo, hi] : c->ranges)
                labels.push_back(fortran() ? std::to_string(lo) + ":" + std::to_string(hi) : ada() ? std::to_string(lo) + " .. " + std::to_string(hi) : std::to_string(lo) + "..." + std::to_string(hi));
            if (c->is_default) pending_default = true;
            std::vector<ir::Node*> stmts = c->body;
            if (stmts.empty()) continue;
            bool dropped = false;
            if (const auto* b = ir::get<ir::Break>(stmts.back()); b != nullptr && !b->label) {
                stmts.pop_back();
                dropped = true;
            }
            if (!dropped && !ends(stmts.empty() ? nullptr : stmts.back()) && ci + 1 != sw.cases.size()) decline("a switch whose case falls through (" + where_ + ")");
            if (pending_default) {
                if (!labels.empty()) decline("a default shared with other cases (" + where_ + ")");
                line(fortran() ? "case default" : ada() ? "when others =>" : "else => {");
                has_default = true;
            } else {
                const std::string j = text::join(labels, ada() ? " | " : ", ");
                line(fortran() ? "case (" + j + ")" : ada() ? "when " + j + " =>" : j + " => {");
            }
            ++depth_;
            const std::size_t before = out_.size();
            for (ir::Node* x : stmts) stmt(x);
            if (ada() && out_.size() == before) line("null;");
            --depth_;
            if (zig()) line("},");
            labels.clear();
            pending_default = false;
        }
        loops_.pop_back();
        if (!has_default) {
            if (ada()) line("when others => null;");
            if (zig()) line("else => {},");
        }
        line(fortran() ? "end select" : ada() ? "end case;" : "}");
    }

    // ---- declarations
    std::string param_name(const ir::Param& p, bool copy) { return (copy ? "in_" : "") + local(p.sym->name); }
    std::string signature(const ir::MethodDecl& md) {
        where_ = md.name.value_or("");
        std::string params;
        std::set<std::string> saved_mut = mutated_;
        mutate_scan(md);
        const bool fn = !is_void(md.ret);
        for (std::size_t i = 0; i < md.params.size(); ++i) {
            const auto* p = ir::get<ir::Param>(md.params[i]);
            if (&md == main_) continue;
            const ir::TypeP type = p->type ? p->type : p->sym->type;
            const bool by_ref = md.sym && i < md.sym->refs.size() && md.sym->refs[i] != ir::PassMode::ByValue;
            if (by_ref && fortran()) decline("a parameter passed by reference (" + where_ + ")");
            const bool copy = mutated_.contains(p->sym->name) && !fortran() && !by_ref;
            const std::string n = fortran() ? local(p->sym->name) : param_name(*p, copy);
            params += (i ? (ada() ? "; " : ", ") : "") + (ada() ? n + " : " + (by_ref ? "in out " : "") + ty(type) : zig() ? n + ": " + (by_ref ? "*" : "") + ty(type) : n);
        }
        mutated_ = saved_mut;
        const std::string name = name_override_.empty() ? own_name(md) : name_override_;
        if (!self_type_.empty()) params = (ada() ? "Self : " + self_type_ : fortran() ? std::string("self") : "self: " + self_type_) + (params.empty() ? "" : (ada() ? "; " : ", ") + params);
        if (ada()) return std::string(fn ? "function " : "procedure ") + name + ((md.params.empty() && self_type_.empty()) || &md == main_ ? "" : " (" + params + ")") + (fn ? " return " + ty(md.ret) : "");
        return name + "(" + params + ")";
    }
    void mutate_scan(const ir::MethodDecl& md) {
        std::vector<ir::Node*> roots;
        if (const auto* one = std::get_if<ir::Node*>(&md.body)) roots.push_back(*one);
        else roots = std::get<std::vector<ir::Node*>>(md.body);
        for (ir::Node* r : roots)
            if (r != nullptr)
                for (ir::Node* n : ir::walk(r)) {
                    ir::Node* target = nullptr;
                    if (const auto* a = ir::get<ir::Assign>(n)) target = a->target;
                    else if (const auto* u = ir::get<ir::Unary>(n); u != nullptr && (u->op == "++" || u->op == "--")) target = u->x;
                    const ir::Node* root = target;
                    while (const auto* sel = root != nullptr ? ir::get<ir::Select>(root) : nullptr) root = sel->obj;
                    if (const auto* nm = root ? ir::get<ir::Name>(root) : nullptr)
                        if (nm->sym->kind == ir::SymKind::Param && (root == target || (cls_of_type(root->type) != nullptr && cls_of_type(root->type)->value))) mutated_.insert(nm->sym->name);
                    if (ada()) {   // (a parameter is a constant: a struct's method and a `ref` argument take it as `in out`)
                        const auto param_root = [](const ir::Node* x) -> const ir::Name* {
                            while (x != nullptr) {
                                if (const auto* p = ir::get<ir::Paren>(x)) x = p->x;
                                else if (const auto* sl = ir::get<ir::Select>(x)) x = sl->obj;
                                else if (const auto* ix = ir::get<ir::Index>(x)) x = ix->arr;
                                else break;
                            }
                            const auto* nm2 = x != nullptr ? ir::get<ir::Name>(x) : nullptr;
                            return nm2 != nullptr && nm2->sym->kind == ir::SymKind::Param ? nm2 : nullptr;
                        };
                        if (const auto* call = ir::get<ir::Call>(n)) {
                            if (call->target != nullptr && cls_of_type(call->target->type) != nullptr && cls_of_type(call->target->type)->value)
                                if (const auto* pn = param_root(call->target)) mutated_.insert(pn->sym->name);
                            for (std::size_t ai = 0; ai < call->args.size(); ++ai)
                                if (call->sym && ai < call->sym->refs.size() && call->sym->refs[ai] != ir::PassMode::ByValue)
                                    if (const auto* pn = param_root(call->args[ai])) mutated_.insert(pn->sym->name);
                        }
                    }
                }
    }
    std::string global_decl(const ir::FieldDecl& f) {
        where_ = f.sym->name;
        const std::string n = mangle(f.sym->name);
        const ir::TypeP type = f.type ? f.type : f.sym->type;
        const std::string t = ty(type);
        if (is_string(type)) {
            if (fortran()) return "    " + t + " :: " + n + "\n";
            if (ada()) return "    " + n + " : " + t + " := Null_Unbounded_String;\n";
            return "var " + n + ": " + t + " = \"\";\n";
        }
        if (is_array(type)) {
            if (fortran()) return "    " + t + " :: " + n + "(:) => null()\n";
            if (ada()) return "    " + n + " : " + t + " := null;\n";
            return "var " + n + ": " + t + " = undefined;\n";
        }
        if (prim_of(type) == nullptr) decline("a static variable of an object type (" + where_ + ")");
        const bool boolean = prim_of(type)->prim == ir::Prim::Bool;
        if (fortran()) return "    " + t + " :: " + n + " = " + (boolean ? ".false." : "0") + "\n";
        if (ada()) return "    " + n + " : " + t + " := " + (boolean ? "False" : is_float(type) ? "0.0" : "0") + ";\n";
        return "var " + n + ": " + t + " = " + (boolean ? "false" : "0") + ";\n";
    }

    std::string procedure(const ir::MethodDecl& md, bool) {
        where_ = md.name.value_or("");
        names_.clear();
        used_.clear();
        decls_.clear();
        mutated_.clear();
        ignored_.clear();
        loops_.clear();
        out_.clear();
        depth_ = zig() ? 1 : 2;
        const bool fn = !is_void(md.ret);
        ret_ = md.ret;
        self_used_ = false;
        refs_.clear();
        const bool is_main = &md == main_;
        mutate_scan(md);
        if (is_main)
            for (const ir::Node* p : md.params) ignored_.insert(ir::get<ir::Param>(p)->sym->name);
        std::set<std::string> used;
        {
            std::vector<ir::Node*> roots;
            if (const auto* one = std::get_if<ir::Node*>(&md.body)) roots.push_back(*one);
            else roots = std::get<std::vector<ir::Node*>>(md.body);
            for (ir::Node* r : roots)
                if (r != nullptr)
                    for (ir::Node* n : ir::walk(r))
                        if (const auto* nm = ir::get<ir::Name>(n)) used.insert(nm->sym->name);
        }
        const std::string sig = signature(md);
        if (ada()) specs_.push_back(sig);
        // parameters are named by signature(); declare their types and copies
        std::vector<std::string> pdecl, copies;
        for (std::size_t i = 0; i < md.params.size() && !is_main; ++i) {
            const auto* p = ir::get<ir::Param>(md.params[i]);
            const ir::TypeP type = p->type ? p->type : p->sym->type;
            const bool by_ref = md.sym && i < md.sym->refs.size() && md.sym->refs[i] != ir::PassMode::ByValue;
            if (by_ref) refs_.insert(p->sym->name);
            const bool copy = mutated_.contains(p->sym->name) && !fortran() && !by_ref;
            const std::string n = local(p->sym->name);
            if (fortran()) pdecl.push_back(fortran_pdecl(type, n));
            if (copy) copies.push_back(n);
            if (copy && ada()) decls_.push_back(n + " : " + ty(type) + " := in_" + n);
            if (copy && zig()) {
                line("var " + n + ": " + ty(type) + " = in_" + n + ";");
                line("_ = &" + n + ";");
            }
            if (!copy && zig() && !used.contains(p->sym->name)) line("_ = " + n + ";");
        }
        if (fortran() && !self_type_.empty()) pdecl.insert(pdecl.begin(), self_type_ + " :: self");
        if (is_main) {
            enum_start();
            for (const ir::FieldDecl* f : fields_) {
                if (f->init == nullptr) continue;
                where_ = f->sym->name;
                if (fortran() && is_array(f->type ? f->type : f->sym->type)) {
                    if (const auto* na = ir::get<ir::NewArray>(f->init)) make_array(mangle(f->sym->name), *na);
                    else line(mangle(f->sym->name) + " => " + expr(f->init).code);
                    continue;
                }
                line(mangle(f->sym->name) + (fortran() || zig() ? " = " : " := ") + expr(f->init).code + (fortran() ? "" : ";"));
            }
        }
        std::vector<ir::Node*> stmts;
        if (const auto* one = std::get_if<ir::Node*>(&md.body)) {
            if (*one != nullptr) {
                if (const auto* b = ir::get<ir::Block>(*one)) stmts = b->stmts;
                else stmts = {*one};
            }
        } else {
            stmts = std::get<std::vector<ir::Node*>>(md.body);
        }
        where_ = md.name.value_or("");
        if (is_ctor_) {   // the other constructor or the base's first, then the fields' initialisers (not after this(...)), then the rest
            std::size_t from = 0;
            bool chained = false;
            const Cls& c = classes_.at(self_class_);
            if (!stmts.empty())
                if (const auto* cc = ir::get<ir::CtorCall>(stmts[0])) {
                    from = 1;
                    chained = cc->kind.value_or("").starts_with("this");
                    stmt(stmts[0]);
                }
            if (from == 0 && !c.base.empty()) {
                const Cls& b = classes_.at(c.base);
                self_used_ = true;
                emit(call_stmt(fortran(), b.san + "_init" + std::to_string(ctor_index(b, 0)) + (ada() ? "(Self)" : "(self)")));
            }
            if (!chained) field_inits(c);
            for (std::size_t i = from; i < stmts.size(); ++i) stmt(stmts[i]);
        } else {
            for (ir::Node* s : stmts) stmt(s);
        }
        if (zig() && !self_type_.empty() && !self_used_) out_ = "    _ = self;\n" + out_;
        std::string text;
        const std::string pad = zig() ? "" : "    ";
        if (fortran()) {
            const std::string name = name_override_.empty() ? own_name(md) : name_override_;
            text += pad + "recursive " + (fn ? "function " : "subroutine ") + sig + (fn ? " result(r_)" : "") + "\n";
            for (const std::string& d : pdecl) text += pad + "    " + d + "\n";
            if (fn) text += pad + "    " + ty(md.ret) + " :: " + vn(md.ret, "r_") + "\n";
            for (const std::string& d : decls_) text += pad + "    " + d + "\n";
            text += out_ + pad + "end " + (fn ? "function " : "subroutine ") + name + "\n\n";
        } else if (ada()) {
            text += pad + sig + " is\n";
            for (const std::string& d : decls_) text += pad + "    " + d + ";\n";
            text += pad + "begin\n" + (out_.empty() ? pad + "    null;\n" : out_) + pad + "end " + (name_override_.empty() ? own_name(md) : name_override_) + ";\n\n";
        } else {
            text += "fn " + sig + " " + (fn ? ty(md.ret) : "void") + " {\n" + out_ + "}\n\n";
        }
        return text;
    }
};

std::optional<std::filesystem::path> find_tool(const char* env, const char* relative, const char* exe) {
    namespace stdfs = std::filesystem;
    const auto is_file = [](const stdfs::path& p) {
        std::error_code ec;
        return stdfs::is_regular_file(p, ec);
    };
    if (const auto e = fs::get_env(env); e && is_file(fs::from_text(*e))) return fs::from_text(*e);
    if (const auto own = toolfind::in_toolchains(relative)) return *own;
    if (const auto path = fs::get_env("PATH"))
        for (const std::string_view dir : text::split(*path, ';'))
            if (!dir.empty() && is_file(fs::from_text(dir) / exe)) return fs::from_text(dir) / exe;
    return std::nullopt;
}

}  // namespace

std::vector<File> files(std::span<ir::Node* const> units, Dialect dialect) {
    Emitter emitter(units, dialect);
    return emitter.run();
}

std::optional<std::filesystem::path> find_gfortran() { return find_tool("CB_GFORTRAN", "msys2/mingw64/bin/gfortran.exe", "gfortran.exe"); }
std::optional<std::filesystem::path> find_gnatmake() { return find_tool("CB_GNATMAKE", "msys2/mingw64/bin/gnatmake.exe", "gnatmake.exe"); }
std::optional<std::filesystem::path> find_zig() { return find_tool("CB_ZIG", "zig/zig.exe", "zig.exe"); }

}  // namespace cb::translate::backends::proc_l2
