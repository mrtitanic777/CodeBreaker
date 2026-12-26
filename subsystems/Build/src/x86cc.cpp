// x86cc.cpp -- see x86cc.hpp. The compilers are the kernel's (Core.dll's BdCompileSource). A body the caller gives is built by its calls of
// a BodyBuilder; here each call is one step of the kernel's (CbBodyStep).
#include "build/x86cc/x86cc.hpp"

#include <exception>
#include <utility>

#include "tool_calls.hpp"

namespace cb::build::x86cc {

namespace {

class KernelBuilder final : public BodyBuilder {
public:
    explicit KernelBuilder(const CbBodyBuilder& builder) : b_(builder) {}

    void expression_start() override { step({.operation = CB_BODY_EXPRESSION_START}); }
    Value name(std::string_view id, bool called) override { return value(with_text(CB_BODY_NAME, id, called)); }
    std::optional<Macro> macro(std::string_view id) override {
        Macro found;
        std::int32_t params = -1;
        const auto token = [](void* context, const char* text, std::size_t size, std::int32_t parameter) {
            static_cast<Macro*>(context)->body.push_back({std::string(text, size), parameter});
        };
        if (b_.macro(b_.builder, id.data(), id.size(), &params, token, &found) == 0) return std::nullopt;
        found.params = params;
        return found;
    }
    Value integer(std::uint64_t bits, IntType type) override {
        return value({.operation = CB_BODY_INTEGER, .detail = static_cast<std::uint32_t>(type), .number = bits});
    }
    Value binary(BinaryOp op, Value left, Value right) override { return value(two(CB_BODY_BINARY, op, left, right)); }
    Value unary(UnaryOp op, Value x) override { return value(two(CB_BODY_UNARY, op, x, {})); }
    Value assign(AssignOp op, Value target, Value v) override { return value(two(CB_BODY_ASSIGN, op, target, v)); }
    Type type(std::string_view text) override { return made_type(with_text(CB_BODY_TYPE, text, 0)).value_or(Type{}); }
    std::optional<Type> base_type(std::string_view words) override { return made_type(with_text(CB_BODY_BASE_TYPE, words, 0)); }
    Type pointer_to(Type to) override {
        return made_type({.operation = CB_BODY_POINTER_TO, .left = to.type, .modifiers = to.mods}).value_or(Type{});
    }
    Value cast(Type type, Value x) override {
        return value({.operation = CB_BODY_CAST, .left = type.type, .right = x.tree, .modifiers = type.mods});
    }
    Value member(Value object, std::string_view field, bool arrow) override {
        CbBodyStep s = with_text(CB_BODY_MEMBER, field, arrow);
        s.left = object.tree;
        return value(s);
    }
    Value index(Value array, Value i) override { return value(two(CB_BODY_INDEX, 0, array, i)); }
    Value comma(Value left, Value right) override { return value(two(CB_BODY_COMMA, 0, left, right)); }
    Logic logical_left(bool and_, Value left) override {
        const CbBodyTree t = step({.operation = CB_BODY_LOGICAL_LEFT, .detail = and_ ? 1u : 0u, .left = left.tree}).second;
        return {t.tree, (t.flags & kAnd) != 0, (t.flags & kSkipped) != 0};
    }
    Value logical(Logic left, Value right) override {
        const std::uint32_t flags = (left.and_ ? kAnd : 0) | (left.skipped ? kSkipped : 0);
        return value({.operation = CB_BODY_LOGICAL, .left = left.tree, .right = right.tree, .flags = flags});
    }
    Value call_start(Value function, bool has_args) override { return value(two(CB_BODY_CALL_START, has_args, function, {})); }
    void call_arg(Value arg) override { step(two(CB_BODY_CALL_ARGUMENT, 0, arg, {})); }
    Value call_end(Value last) override { return value(two(CB_BODY_CALL_END, 0, last, {})); }

    void statement() override { step({.operation = CB_BODY_STATEMENT}); }
    void label(std::string_view name) override { step(with_text(CB_BODY_LABEL, name, 0)); }
    void expression(Value v, Next next) override { step(two(CB_BODY_EXPRESSION, next, v, {})); }
    void empty(Next next) override { ends(CB_BODY_EMPTY, next); }
    void return_value(Value v, Next next) override { step(two(CB_BODY_RETURN_VALUE, next, v, {})); }
    void return_void(Next next) override { ends(CB_BODY_RETURN_VOID, next); }
    void break_(Next next) override { ends(CB_BODY_BREAK, next); }
    void continue_(Next next) override { ends(CB_BODY_CONTINUE, next); }
    void goto_(std::string_view label, Next next) override { step(with_text(CB_BODY_GOTO, label, static_cast<std::uint32_t>(next))); }
    void open() override { step({.operation = CB_BODY_OPEN}); }
    void close(Next next) override { ends(CB_BODY_CLOSE, next); }
    void if_(Value cond) override { step(two(CB_BODY_IF, 0, cond, {})); }
    void while_() override { step({.operation = CB_BODY_WHILE}); }
    void while_cond(Value cond) override { step(two(CB_BODY_WHILE_CONDITION, 0, cond, {})); }
    void do_() override { step({.operation = CB_BODY_DO}); }
    void do_while(Value cond, Next next) override { step(two(CB_BODY_DO_WHILE, next, cond, {})); }
    void for_() override { step({.operation = CB_BODY_FOR}); }
    void for_init(Value init) override { step(two(CB_BODY_FOR_START, 0, init, {})); }
    void for_loop() override { step({.operation = CB_BODY_FOR_LOOP}); }
    void for_cond(Value cond) override { step(two(CB_BODY_FOR_CONDITION, 0, cond, {})); }
    void for_step(Value s) override { step(two(CB_BODY_FOR_STEP, 0, s, {})); }
    void switch_(Value v) override { step(two(CB_BODY_SWITCH, 0, v, {})); }
    void case_(std::int64_t v) override { step({.operation = CB_BODY_CASE, .number = static_cast<std::uint64_t>(v)}); }
    void default_() override { step({.operation = CB_BODY_DEFAULT}); }

    bool failed() const override { return step({.operation = CB_BODY_HAS_FAILED}).first != 0; }
    const std::string& why() const override {
        b_.why(b_.builder, [](void* context, std::uint32_t, const char* text, std::size_t size) {
            static_cast<std::string*>(context)->assign(text, size);
        }, &why_);
        return why_;
    }

private:
    static constexpr std::uint32_t kAnd = 1, kSkipped = 2;   // (CbBodyTree's flags of a `x &&`)

    std::pair<std::uint32_t, CbBodyTree> step(const CbBodyStep& s) const {
        CbBodyTree made{};
        const std::uint32_t is = b_.step(b_.builder, &s, &made);
        return {is, made};
    }
    template <class Detail>
    static CbBodyStep two(std::uint32_t operation, Detail detail, Value left, Value right) {
        return {.operation = operation, .detail = static_cast<std::uint32_t>(detail), .left = left.tree, .right = right.tree};
    }
    static CbBodyStep with_text(std::uint32_t operation, std::string_view text, std::uint32_t detail) {
        return {.operation = operation, .detail = detail, .text = text.data(), .textSize = text.size()};
    }
    Value value(const CbBodyStep& s) const { return {step(s).second.tree}; }
    std::optional<Type> made_type(const CbBodyStep& s) const {
        const auto [is, made] = step(s);
        if (is == 0) return std::nullopt;
        return Type{made.tree, made.modifiers};
    }
    void ends(std::uint32_t operation, Next next) { step({.operation = operation, .detail = static_cast<std::uint32_t>(next)}); }

    const CbBodyBuilder& b_;
    mutable std::string why_;
};

// The caller's bodies, and what one of them threw: it is thrown again when the kernel has returned.
struct Bodies {
    BodySource& source;
    std::exception_ptr thrown;
};

CbBodySource kernel_bodies(Bodies& bodies) {
    CbBodySource out{};
    out.size = sizeof out;
    out.context = &bodies;
    out.gives = [](void* context, const char* function, std::size_t size) -> std::uint32_t {
        Bodies& b = *static_cast<Bodies*>(context);
        try {
            return !b.thrown && b.source.gives({function, size}) ? 1 : 0;
        } catch (...) {
            b.thrown = std::current_exception();
            return 0;
        }
    };
    out.build = [](void* context, const char* function, std::size_t size, const CbBodyBuilder* builder) {
        Bodies& b = *static_cast<Bodies*>(context);
        try {
            KernelBuilder calls(*builder);
            b.source.build({function, size}, calls);
        } catch (...) {
            b.thrown = std::current_exception();
        }
    };
    return out;
}

}  // namespace

bool available() { return tool_calls::calls().available; }

std::string_view identity() { return tool_calls::calls().compilers; }

Run compile(Target target, const std::vector<std::string>& args, const std::filesystem::path& folder,
            const std::map<std::string, std::string>& environment, BodySource* bodies, MemoryFiles* files) {
    const std::uint32_t compiler = target == Target::i86 ? CB_COMPILER_I86 : CB_COMPILER_I386;
    return tool_calls::run("x86cc", args, folder, environment, [&](CbToolRun& run) {
        if (bodies == nullptr) return tool_calls::calls().compile(compiler, &run, nullptr);
        Bodies given{*bodies, nullptr};
        const CbBodySource source = kernel_bodies(given);
        const CbStatus status = tool_calls::calls().compile(compiler, &run, &source);
        if (given.thrown) std::rethrow_exception(given.thrown);
        return status;
    }, files);
}

void install() {
    auto with = [](Target t) {
        return [t](const std::vector<std::string>& args, const std::filesystem::path& folder, const std::map<std::string, std::string>& env) {
            return compile(t, args, folder, env);
        };
    };
    tool_calls::install("CB_WCC", {{"wcc.exe", with(Target::i86)},
                                   {"wcc", with(Target::i86)},
                                   {"wcc386.exe", with(Target::i386)},
                                   {"wcc386", with(Target::i386)}});
}

}  // namespace cb::build::x86cc
