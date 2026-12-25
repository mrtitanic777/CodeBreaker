#include "BodyCalls.hpp"

#include <optional>
#include <string>

namespace {

using cb::build::x86cc::AssignOp;
using cb::build::x86cc::BinaryOp;
using cb::build::x86cc::BodyBuilder;
using cb::build::x86cc::IntType;
using cb::build::x86cc::Macro;
using cb::build::x86cc::MacroToken;
using cb::build::x86cc::Next;
using cb::build::x86cc::UnaryOp;

constexpr uint32_t FlagAnd = 1, FlagSkipped = 2;

uint32_t GiveValue(BodyBuilder::Value value, CbBodyTree& tree) {
    tree.tree = value.tree;
    return 1;
}

uint32_t GiveType(BodyBuilder::Type type, CbBodyTree& tree) {
    tree.tree = type.type;
    tree.modifiers = type.mods;
    return 1;
}

uint32_t CB_CALL Step(void* context, const CbBodyStep* step, CbBodyTree* given) {
    BodyBuilder& b = *static_cast<BodyBuilder*>(context);
    CbBodyTree unused{};
    CbBodyTree& tree = given == nullptr ? unused : *given;
    tree = CbBodyTree{};
    const BodyBuilder::Value left{step->left}, right{step->right};
    const BodyBuilder::Type type{step->left, step->modifiers};
    const std::string_view text(step->text == nullptr ? "" : step->text, step->text == nullptr ? 0 : step->textSize);
    const Next next = static_cast<Next>(step->detail);
    const bool yes = step->detail != 0;
    switch (step->operation) {
    case CB_BODY_EXPRESSION_START: b.expression_start(); return 1;
    case CB_BODY_NAME: return GiveValue(b.name(text, yes), tree);
    case CB_BODY_INTEGER: return GiveValue(b.integer(step->number, static_cast<IntType>(step->detail)), tree);
    case CB_BODY_BINARY: return GiveValue(b.binary(static_cast<BinaryOp>(step->detail), left, right), tree);
    case CB_BODY_UNARY: return GiveValue(b.unary(static_cast<UnaryOp>(step->detail), left), tree);
    case CB_BODY_ASSIGN: return GiveValue(b.assign(static_cast<AssignOp>(step->detail), left, right), tree);
    case CB_BODY_TYPE: return GiveType(b.type(text), tree);
    case CB_BODY_BASE_TYPE: {
        const std::optional<BodyBuilder::Type> base = b.base_type(text);
        return base ? GiveType(*base, tree) : 0;
    }
    case CB_BODY_POINTER_TO: return GiveType(b.pointer_to(type), tree);
    case CB_BODY_CAST: return GiveValue(b.cast(type, right), tree);
    case CB_BODY_MEMBER: return GiveValue(b.member(left, text, yes), tree);
    case CB_BODY_INDEX: return GiveValue(b.index(left, right), tree);
    case CB_BODY_COMMA: return GiveValue(b.comma(left, right), tree);
    case CB_BODY_LOGICAL_LEFT: {
        const BodyBuilder::Logic logic = b.logical_left(yes, left);
        tree.tree = logic.tree;
        tree.flags = (logic.and_ ? FlagAnd : 0) | (logic.skipped ? FlagSkipped : 0);
        return 1;
    }
    case CB_BODY_LOGICAL:
        return GiveValue(b.logical({step->left, (step->flags & FlagAnd) != 0, (step->flags & FlagSkipped) != 0}, right), tree);
    case CB_BODY_CALL_START: return GiveValue(b.call_start(left, yes), tree);
    case CB_BODY_CALL_ARGUMENT: b.call_arg(left); return 1;
    case CB_BODY_CALL_END: return GiveValue(b.call_end(left), tree);
    case CB_BODY_STATEMENT: b.statement(); return 1;
    case CB_BODY_LABEL: b.label(text); return 1;
    case CB_BODY_EXPRESSION: b.expression(left, next); return 1;
    case CB_BODY_EMPTY: b.empty(next); return 1;
    case CB_BODY_RETURN_VALUE: b.return_value(left, next); return 1;
    case CB_BODY_RETURN_VOID: b.return_void(next); return 1;
    case CB_BODY_BREAK: b.break_(next); return 1;
    case CB_BODY_CONTINUE: b.continue_(next); return 1;
    case CB_BODY_GOTO: b.goto_(text, next); return 1;
    case CB_BODY_OPEN: b.open(); return 1;
    case CB_BODY_CLOSE: b.close(next); return 1;
    case CB_BODY_IF: b.if_(left); return 1;
    case CB_BODY_WHILE: b.while_(); return 1;
    case CB_BODY_WHILE_CONDITION: b.while_cond(left); return 1;
    case CB_BODY_DO: b.do_(); return 1;
    case CB_BODY_DO_WHILE: b.do_while(left, next); return 1;
    case CB_BODY_FOR: b.for_(); return 1;
    case CB_BODY_FOR_START: b.for_init(left); return 1;
    case CB_BODY_FOR_LOOP: b.for_loop(); return 1;
    case CB_BODY_FOR_CONDITION: b.for_cond(left); return 1;
    case CB_BODY_FOR_STEP: b.for_step(left); return 1;
    case CB_BODY_SWITCH: b.switch_(left); return 1;
    case CB_BODY_CASE: b.case_(static_cast<int64_t>(step->number)); return 1;
    case CB_BODY_DEFAULT: b.default_(); return 1;
    case CB_BODY_HAS_FAILED: return b.failed() ? 1 : 0;
    default: return 0;
    }
}

uint32_t CB_CALL GiveMacro(void* context, const char* name, size_t size, int32_t* parameterCount, CbMacroTokenRoutine token,
                           void* tokenContext) {
    const std::optional<Macro> macro = static_cast<BodyBuilder*>(context)->macro({name, size});
    if (!macro) {
        return 0;
    }
    *parameterCount = macro->params;
    for (const MacroToken& each : macro->body) {
        token(tokenContext, each.text.data(), each.text.size(), each.param);
    }
    return 1;
}

void CB_CALL Why(void* context, CbToolTextRoutine text, void* textContext) {
    const std::string& why = static_cast<BodyBuilder*>(context)->why();
    text(textContext, CB_TOOL_ERRORS, why.data(), why.size());
}

}  // namespace

bool Core::CallerBodies::gives(std::string_view function) const {
    return source_.gives(source_.context, function.data(), function.size()) != 0;
}

void Core::CallerBodies::build(std::string_view function, BodyBuilder& builder) {
    const CbBodyBuilder calls{&builder, Step, GiveMacro, Why};
    source_.build(source_.context, function.data(), function.size(), &calls);
}
