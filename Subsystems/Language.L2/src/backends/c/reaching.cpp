// translate/backends/c/reaching.cpp -- which assignments of a variable reach which of its uses.
//
// The decompiler gives one variable to several values that never live at once (iVar4: a count, a call's answer, the place of a message). What
// one assignment's value is used as is asked of the uses that assignment reaches, not of every use of the name. A forward walk of the
// statements: branches join, loops and gotos run until nothing is added. Where it cannot tell it adds, so an assignment may be said to reach
// a use it does not, never the other way round.
#include <map>
#include <set>

#include "l2/backends/c/ctree.hpp"

namespace cb::translate::ctree {

namespace {

using Defs = std::set<Id>;

class Walker {
public:
    explicit Walker(std::string name) : name_(std::move(name)) {}

    Reaching run(const X& body) {
        for (bool more = true; more;) {
            grown_ = false;
            Defs in{nullptr};   // (nullptr: the value it has on entry)
            block(body, in);
            more = grown_;
        }
        return std::move(out_);
    }

private:
    bool ours(const X& e) const { return !e.is_none() && e.get("node") == "Name" && sym_name(e) == name_; }

    void add(Defs& to, const Defs& from) {
        for (const Id d : from) grown_ = to.insert(d).second || grown_;
    }
    static void join(Defs& to, const Defs& from) { to.insert(from.begin(), from.end()); }
    void use(const X& e, const Defs& in) { add(out_.uses[id(e)], in); }

    void children(const X& e, Defs& st) {
        if (ir::Node* n = e.as_node())
            ir::visit(*n, [&](auto& k) { k.each_child([&](ir::Node*& c) { expression(X::node(c), st); }); });
    }

    void expression(const X& e, Defs& st) {
        if (e.is_none()) return;
        const std::string n = node_kind(e);
        if (n == "Name") {
            if (ours(e)) use(e, st);
        } else if (n == "Assign") {
            const X target = e.get("target");
            if (ours(target)) {
                if (py::truthy(e.get("op"))) use(target, st);
                expression(e.get("value"), st);
                st = {id(e)};
            } else
                children(e, st);
        } else if (n == "Unary" && ours(e.get("x"))) {
            const X op = e.get("op");
            use(e.get("x"), st);
            if (op == "++" || op == "--") st = {id(e)};
            else if (op == "&") out_.escapes = true;
        } else if (n == "Binary" && (e.get("op") == "&&" || e.get("op") == "||")) {
            expression(e.get("left"), st);
            Defs right = st;
            expression(e.get("right"), right);
            join(st, right);
        } else if (n == "Cond") {
            expression(e.get("cond"), st);
            Defs other = st;
            expression(e.get("then"), st);
            expression(e.get("orelse"), other);
            join(st, other);
        } else
            children(e, st);
    }

    void block(const X& body, Defs& st) {
        for (const X& s : stmts(body)) statement(s, st);
    }

    // A loop: `test` before the body (while, for) or after it (do), `step` after the body and at `continue`.
    void loop(const X& test, const std::vector<X>& step, const X& body, bool test_first, Defs& st) {
        breaks_.emplace_back();
        continues_.emplace_back();
        Defs head = st, left;
        for (std::size_t size = 0; size != head.size();) {
            size = head.size();
            Defs at = head;
            if (test_first) {
                expression(test, at);
                join(left, at);
            }
            block(body, at);
            join(at, continues_.back());
            for (const X& e : step) statement(e, at);
            if (!test_first) {
                expression(test, at);
                join(left, at);
            }
            join(head, at);
        }
        join(left, breaks_.back());
        breaks_.pop_back();
        continues_.pop_back();
        st = std::move(left);
    }

    void statement(const X& s, Defs& st) {
        if (s.is_none()) return;
        const std::string n = node_kind(s);
        if (n == "Block") block(s.get("stmts"), st);
        else if (n == "If") {
            expression(s.get("cond"), st);
            Defs other = st;
            block(s.get("then"), st);
            block(s.get("orelse"), other);
            join(st, other);
        } else if (n == "While") loop(s.get("cond"), {}, s.get("body"), true, st);
        else if (n == "DoWhile") loop(s.get("cond"), {}, s.get("body"), false, st);
        else if (n == "For") {
            block(s.get("init"), st);
            loop(s.get("cond"), stmts(s.get("update")), s.get("body"), true, st);
        } else if (n == "Switch") {
            expression(s.get("expr"), st);
            breaks_.emplace_back();
            const Defs at = st;
            for (const X& c : stmts(s.get("cases"))) {
                join(st, at);   // (fallen into, or chosen)
                block(c.get("body"), st);
            }
            join(st, at);
            join(st, breaks_.back());
            breaks_.pop_back();
        } else if (n == "Labeled") {
            const std::string label = py::str_of(s.get("label"));
            add(labels_[label], st);
            st = labels_[label];
            block(s.get("body"), st);
        } else if (n == "Goto") {
            add(labels_[py::str_of(s.get("label"))], st);
            st.clear();
        } else if (n == "Break") {
            if (!breaks_.empty()) join(breaks_.back(), st);
            st.clear();
        } else if (n == "Continue") {
            if (!continues_.empty()) join(continues_.back(), st);
            st.clear();
        } else if (n == "Return") {
            expression(s.get("expr"), st);
            st.clear();
        } else if (n == "Local") {
            expression(s.get("init"), st);
            if (sym_name(s) == name_ && !s.get("init").is_none()) st = {id(s)};
        } else
            expression(s, st);   // (an expression statement, or an expression a for keeps bare)
    }

    std::string name_;
    Reaching out_;
    bool grown_ = false;
    std::map<std::string, Defs> labels_;
    std::vector<Defs> breaks_, continues_;
};

}  // namespace

Reaching reaching(const X& body, const std::string& name) { return Walker(name).run(body); }

}  // namespace cb::translate::ctree
