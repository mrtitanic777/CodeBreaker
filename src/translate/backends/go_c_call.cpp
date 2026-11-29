// translate/backends/go_c_call.cpp -- calls of the Go back end's C rule set: the program's own functions, function pointers, and the library the runtime
// (crt.go) and Go's math package stand for (see go_c.hpp).

#include "translate/backends/go_c_internal.hpp"

namespace cb::translate::backends::go_c::detail {

namespace {

std::vector<char> gcc_conversions(const std::string& format) {
    std::vector<char> out;
    for (std::size_t i = 0; i < format.size(); ++i) {
        if (format[i] != '%') continue;
        ++i;
        while (i < format.size() && std::string_view("-+ #0123456789.hlLzjtqI").find(format[i]) != std::string_view::npos) ++i;
        if (i >= format.size()) break;
        if (format[i] == '%') continue;
        out.push_back(format[i]);
    }
    return out;
}

std::string gcc_math_name(std::string_view c) {
    static const std::map<std::string_view, std::string_view> names = {{"sqrt", "Sqrt"}, {"fabs", "Abs"}, {"floor", "Floor"}, {"ceil", "Ceil"}, {"sin", "Sin"},
                                                                       {"cos", "Cos"},   {"tan", "Tan"},  {"exp", "Exp"},     {"log", "Log"},   {"log10", "Log10"},
                                                                       {"pow", "Pow"},   {"fmod", "Mod"}};
    return std::string(names.at(c));
}

}  // namespace

Code Writer::printf_call(const ir::Call& c, std::size_t format_at, bool) {
    const auto* fmt = format_at < c.args.size() ? ir::get<ir::Lit>(strip(c.args[format_at])) : nullptr;
    if (fmt == nullptr || !std::holds_alternative<std::string>(fmt->value)) throw Decline("printf with a format that is not a string literal");
    const std::string& format = std::get<std::string>(fmt->value);
    const std::vector<char> conv = gcc_conversions(format);
    if (conv.size() + format_at + 1 > c.args.size()) throw Decline("printf with fewer arguments than its format asks for");
    std::vector<std::string> args = {go_emit::go_bytes(format)};
    for (std::size_t i = 0; i < conv.size(); ++i) {
        const ir::Node* arg = c.args[format_at + 1 + i];
        if (conv[i] == 's') args.push_back(pointer_value(arg, Cls::Span).text);
        else if (is_ptr(arg->type)) throw Decline("printf of a pointer value (its address has no Go meaning)");
        else args.push_back(typed(value(arg)).text);
    }
    return Code{"crt.Printf(" + go_emit::join(args) + ")", ir::i32_type()};
}

Code Writer::library(Lib lib, const ir::Call& c, const ir::Node& n) {
    const std::string& name = c.sym->name;
    const auto arg = [&](std::size_t i) -> const ir::Node* {
        if (i >= c.args.size()) throw Decline("a call of " + name + " with too few arguments");
        return c.args[i];
    };
    const auto span = [&](std::size_t i) { return pointer_value(arg(i), Cls::Span).text; };
    const auto num = [&](std::size_t i, const ir::TypeP& to) { return convert(value(arg(i)), to, arg(i)).text; };
    switch (lib) {
        case Lib::Printf: return printf_call(c, 0, false);
        case Lib::Puts: return Code{"crt.Puts(" + span(0) + ")", ir::i32_type()};
        case Lib::Putchar: return Code{"crt.Putchar(" + typed(value(arg(0))).text + ")", ir::i32_type()};
        case Lib::Strlen: return Code{"crt.Strlen(" + span(0) + ")", n.type};
        case Lib::Strcmp: return Code{"crt.Strcmp(" + span(0) + ", " + span(1) + ")", ir::i32_type()};
        case Lib::Strcpy: return Code{"crt.Strcpy(" + span(0) + ", " + span(1) + ")", n.type};
        case Lib::Memset: {
            // memset(&x, 0, sizeof x) of one object: the object set to its zero value
            const ir::Node* target = strip(arg(0));
            const auto* amp = ir::get<ir::Unary>(target);
            const auto* zero = ir::get<ir::Lit>(strip(arg(1)));
            const auto* zv = zero != nullptr ? std::get_if<std::int64_t>(&zero->value) : nullptr;
            if (amp != nullptr && amp->op == "&" && !ir::is<ir::Index>(strip_paren(amp->x)) && !is_array(amp->x->type)) {
                if (zv == nullptr || *zv != 0) throw Decline("memset of one object to a value but zero");
                return Code{lvalue(amp->x) + " = " + p_.gtype(amp->x->type) + "{}", n.type};
            }
            return Code{"crt.Memset(" + span(0) + ", " + typed(value(arg(1))).text + ", " + num(2, ir::prim_type(ir::Prim::U64)) + ")", n.type};
        }
        case Lib::Memcpy: return Code{"crt.Memcpy(" + span(0) + ", " + span(1) + ", " + num(2, ir::prim_type(ir::Prim::U64)) + ")", n.type};
        case Lib::Abs: return Code{"crt.Abs(" + typed(value(arg(0))).text + ")", n.type};
        case Lib::Math1: p_.need_math(); return Code{"math." + gcc_math_name(name) + "(" + typed(value(arg(0))).text + ")", n.type};
        case Lib::Math2: p_.need_math(); return Code{"math." + gcc_math_name(name) + "(" + typed(value(arg(0))).text + ", " + typed(value(arg(1))).text + ")", n.type};
        case Lib::Exit: return Code{"crt.Exit(int(" + typed(value(arg(0))).text + "))", n.type};
        case Lib::Atoi: return Code{"crt.Atoi(" + span(0) + ")", n.type};
        case Lib::Free: return Code{"_ = " + span(0), n.type};
        default: throw Decline("the library function " + name + " as a value");
    }
}

Code Writer::call(const ir::Call& c, const ir::Node& n) {
    if (c.target != nullptr || !c.sym) {
        std::vector<std::string> args;
        for (const ir::Node* a : c.args) {
            if (is_ptr(a->type) || is_array(a->type)) throw Decline("a pointer passed through a function pointer");
            args.push_back(value(a).text);
        }
        return Code{wrap(value(c.target), kAtom) + "(" + go_emit::join(args) + ")", n.type};
    }
    const std::string& name = c.sym->name;
    const ir::MethodDecl* callee = p_.function(name);
    if (callee == nullptr || !ir::present(callee->body)) {
        const Lib lib = lib_of(name);
        if (lib == Lib::None) throw Decline("the library function " + name + " has no Go counterpart in the runtime");
        return library(lib, c, n);
    }
    if (callee->sym && callee->sym->varargs) throw Decline("a call of the program's own variadic function " + name);
    std::vector<std::string> args;
    for (std::size_t i = 0; i < c.args.size(); ++i) {
        const ir::Node* a = c.args[i];
        const auto* param = i < callee->params.size() ? ir::get<ir::Param>(callee->params[i]) : nullptr;
        if (param == nullptr) throw Decline("a call with more arguments than " + name + " has parameters");
        const ir::TypeP pt = param->type ? param->type : param->sym->type;
        if (is_ptr(pt)) args.push_back(pointer_value(a, p_.cls("L:" + name + "." + param->sym->name)).text);
        else args.push_back(convert(value(a), pt, a).text);
    }
    return Code{p_.function_name(name) + "(" + go_emit::join(args) + ")", n.type};
}

}  // namespace cb::translate::backends::go_c::detail
