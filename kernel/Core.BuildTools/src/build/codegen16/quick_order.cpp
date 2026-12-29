#include "build/codegen16/quick_order.hpp"

#include <algorithm>
#include <utility>
#include <vector>

namespace cb::build::codegen16 {

namespace {

bool is_label(const Step& s, int label) { return s.kind == Step::Kind::Label && s.label == label; }

Step made(Step::Kind kind, int label) {
    Step s;
    s.kind = kind;
    s.label = label;
    return s;
}

}  // namespace

void ask_at_the_bottom(Function& f) {
    std::vector<Step>& body = f.body;
    // (`continue` in a loop without an end leads to its start)
    for (std::size_t i = 0; i + 1 < body.size(); ++i) {
        if (body[i].kind != Step::Kind::Label || body[i + 1].kind != Step::Kind::Jump) continue;
        const int from = body[i].label, to = body[i + 1].label;
        if (std::none_of(body.begin(), body.begin() + static_cast<std::ptrdiff_t>(i), [&](const Step& s) { return is_label(s, to); })) continue;
        for (Step& s : body)
            if (s.kind == Step::Kind::Jump && s.label == from) s.label = to;
    }
    for (std::size_t top = 0; top + 1 < body.size(); ++top) {
        // label; if not ... goto out; ... goto label; out:
        const Step question = body[top + 1];
        if (body[top].kind != Step::Kind::Label || question.kind != Step::Kind::Branch) continue;
        const int label = body[top].label;
        std::size_t back = top + 2;
        while (back + 1 < body.size() && !(body[back].kind == Step::Kind::Jump && body[back].label == label && is_label(body[back + 1], question.label))) ++back;
        if (back + 1 >= body.size() || back == top + 2) continue;   // (one with nothing in it stays as it is)
        const int inside = f.labels++;
        const int asked_at = body[back].line, line = body[top].line;
        body[top] = made(Step::Kind::Jump, label);
        body[top].line = line;
        body[top + 1] = made(Step::Kind::Label, inside);
        body[back] = made(Step::Kind::Label, label);
        Step again = question;
        again.label = inside;
        again.when = !question.when;
        again.line = asked_at;
        body.insert(body.begin() + static_cast<std::ptrdiff_t>(back) + 1, std::move(again));
    }
}

}  // namespace cb::build::codegen16
