// decompile/catch_statements.cpp -- catches::write (catch_frames.hpp): the markers in a function's L2, `xRam00500000 = 1; if (iRam00500004 != 0) { the catch } else
// { the try; xRam0050000c = 0; }`, written as `try { } catch () { }`.
// cb-unity: alone

#include "decompile/catch_frames.hpp"

#include <algorithm>
#include <format>
#include <iterator>
#include <optional>
#include <ranges>
#include <string_view>
#include <utility>
#include <variant>

#include "core/json.hpp"
#include "core/text.hpp"
#include "decompile/try_frames.hpp"
#include "l2/l2.hpp"

namespace cb::decompile::catches {

namespace ir = translate::ir;
using ir::Node;
using symbols::cpp_eh::Handler;

namespace {

using List = std::vector<Node*>;

std::ptrdiff_t offset(std::size_t n) { return static_cast<std::ptrdiff_t>(n); }

Node* under(Node* n) {   // (without parentheses and casts)
    for (;;) {
        if (const auto* p = ir::get<ir::Paren>(n)) n = p->x;
        else if (const auto* c = ir::get<ir::Cast>(n)) n = c->x;
        else return n;
    }
}
const std::string* name_of(Node* n) {
    const auto* nm = ir::get<ir::Name>(under(n));
    return nm != nullptr && nm->sym ? &nm->sym->name : nullptr;
}
bool is_named(Node* n, const std::string& name) {
    const std::string* own = name_of(n);
    return own != nullptr && *own == name;
}
List& list_of(ir::Suite& suite) {
    if (!std::holds_alternative<List>(suite)) suite = ir::statements(suite);
    return std::get<List>(suite);
}
ir::Assign* assignment(Node* st) {   // `a = b;`
    auto* e = ir::get<ir::ExprStmt>(st);
    auto* a = e != nullptr && e->expr != nullptr ? ir::get<ir::Assign>(e->expr) : nullptr;
    return a != nullptr && !a->op && a->target != nullptr && a->value != nullptr ? a : nullptr;
}
bool noise(Node* st) {
    const auto* e = ir::get<ir::ExprStmt>(st);
    return st == nullptr || ir::is<ir::Empty>(st) || (e != nullptr && (e->expr == nullptr || ir::is<ir::Empty>(e->expr)));
}
template <class F> void lists(Node* st, const F& f) {   // the lists of statements directly in one
    if (auto* b = ir::get<ir::Block>(st)) {
        f(b->stmts);
    } else if (auto* i = ir::get<ir::If>(st)) {
        f(list_of(i->then));
        f(list_of(i->orelse));
    } else if (auto* w = ir::get<ir::While>(st)) {
        f(list_of(w->body));
    } else if (auto* d = ir::get<ir::DoWhile>(st)) {
        f(list_of(d->body));
    } else if (auto* fr = ir::get<ir::For>(st)) {
        f(list_of(fr->body));
    } else if (auto* l = ir::get<ir::Labeled>(st)) {
        f(list_of(l->body));
    } else if (auto* s = ir::get<ir::Switch>(st)) {
        for (Node* c : s->cases)
            if (auto* cs = ir::get<ir::Case>(c)) f(cs->body);
    } else if (auto* t = ir::get<ir::Try>(st)) {
        if (auto* in = ir::get<ir::Block>(t->body)) f(in->stmts);
        for (Node* c : t->catches)
            if (auto* cs = ir::get<ir::Catch>(c))
                if (auto* in = ir::get<ir::Block>(cs->body)) f(in->stmts);
    }
}
void every_list(List& list, const std::function<void(List&)>& f) {
    f(list);
    for (Node* st : list) lists(st, [&](List& l) { every_list(l, f); });
}
bool always(Node* cond) {
    const auto* l = ir::get<ir::Lit>(under(cond));
    if (l == nullptr) return false;
    if (const auto* b = std::get_if<bool>(&l->value)) return *b;
    const auto* n = std::get_if<std::int64_t>(&l->value);
    return n != nullptr && *n != 0;
}
// Whether what follows a list is never gone on to from its end.
bool leaves(List& list) {
    for (Node* st : list | std::views::reverse) {
        if (noise(st)) continue;
        if (ir::is<ir::Return>(st) || ir::is<ir::Goto>(st) || ir::is<ir::Break>(st) || ir::is<ir::Continue>(st)) return true;
        if (auto* i = ir::get<ir::If>(st)) return leaves(list_of(i->then)) && leaves(list_of(i->orelse));
        if (auto* b = ir::get<ir::Block>(st)) return leaves(b->stmts);
        if (auto* l = ir::get<ir::Labeled>(st)) return leaves(list_of(l->body));
        if (auto* d = ir::get<ir::DoWhile>(st)) return always(d->cond) && std::ranges::none_of(ir::walk(st), [](Node* n) { return ir::is<ir::Break>(n); });
        return false;
    }
    return false;
}

class Writer {
public:
    Writer(ir::MethodDecl& function, const Frame& frame, const Writing& with) : body_(list_of(function.body)), frame_(frame), with_(with) {
        for (const Marker& m : frame.markers) {
            cells_[m.cell] = Cell{m.enters ? What::Begins : What::Ends, &m, 0};
            for (std::size_t k = 0; m.enters && k < frame.tries[m.block].handlers.size(); ++k) {
                cells_[m.asks(k)] = Cell{What::Asks, &m, k};
                cells_[m.object(k)] = Cell{What::Object, &m, k};
            }
        }
    }

    std::string run() {
        every_list(body_, [](List& l) {   // (a list in a list is one)
            for (std::size_t i = 0; i < l.size();) {
                auto* b = ir::get<ir::Block>(l[i]);
                if (b == nullptr) {
                    ++i;
                    continue;
                }
                const List inner = b->stmts;
                l.erase(l.begin() + offset(i));
                l.insert(l.begin() + offset(i), inner.begin(), inner.end());
            }
        });
        drop_keeps();
        scan(body_);
        if (!why_.empty()) return why_;
        drop_marks();
        for (const auto& [cell, c] : caught_) object(cell, *c.first, *c.second);
        scalars();
        for (Node* n : walk())
            if (why_.empty() && cell_of(n) != nullptr) why_ = "the decompiler has a mark where no statement can stand";
        return why_;
    }

    // The catches taken out: what asks for one is never so.
    void leave_out() {
        drop_keeps();
        drop_marks();
        for (Node* n : walk())
            if (cell_of(n) != nullptr) {
                ir::Lit zero;
                zero.value = std::int64_t{0};
                n->kind = ir::Kind(std::in_place_type<ir::Lit>, std::move(zero));
            }
    }

private:
    enum class What { Begins, Ends, Asks, Object };
    struct Cell {
        What what = What::Begins;
        const Marker* marker = nullptr;
        std::size_t handler = 0;
    };

    List walk() const {
        List out;
        for (Node* st : body_)
            for (Node* n : ir::walk(st)) out.push_back(n);
        return out;
    }
    const Cell* cell_of(Node* n) const {   // `iRam00500004`
        const auto* nm = ir::get<ir::Name>(n);
        if (nm == nullptr || !nm->sym) return nullptr;
        const std::size_t at = nm->sym->name.find("Ram");
        if (at == std::string::npos || nm->sym->name.size() < at + 11) return nullptr;
        const auto va = text::parse_int<Va>(std::string_view(nm->sym->name).substr(at + 3, 8), 16);
        const auto it = va ? cells_.find(*va) : cells_.end();
        return it == cells_.end() ? nullptr : &it->second;
    }
    const Cell* marks(Node* st) const {   // `xRam00500000 = 1;`
        const auto* a = assignment(st);
        const Cell* c = a != nullptr ? cell_of(under(a->target)) : nullptr;
        return c != nullptr && (c->what == What::Begins || c->what == What::Ends) ? c : nullptr;
    }
    bool ends(Node* st) const {
        const Cell* c = marks(st);
        return c != nullptr && c->what == What::Ends;
    }
    bool ends(Node* st, std::size_t block) const { return ends(st) && marks(st)->marker->block == block; }
    std::size_t end_of(const List& list, std::size_t block) const {
        return static_cast<std::size_t>(std::ranges::find_if(list, [&](Node* st) { return ends(st, block); }) - list.begin());
    }
    bool nothing(const List& list) const {
        return std::ranges::all_of(list, [&](Node* st) { return noise(st) || ends(st); });
    }
    bool harmless(const List& list) const {
        return std::ranges::all_of(list, [&](Node* st) {
            return std::ranges::none_of(ir::walk(st), [&](Node* n) { return ir::is<ir::New>(n) || (ir::is<ir::Call>(n) && with_.throws(*n)); });
        });
    }
    std::string written(const List& list) const {   // (to tell whether two say the same: the decompiler copies what follows an `if` into its ways)
        std::string out;
        for (Node* st : list) {
            if (noise(st) || ends(st)) continue;
            Node* own = ir::clone(with_.arena, st);
            for (Node* n : ir::walk(own)) n->origin.reset();
            out += json::dump(translate::l2::to_json(*own), json::Style::Compact) + "\n";
        }
        return out;
    }

    void drop_marks() {
        every_list(body_, [&](List& l) { std::erase_if(l, [&](Node* st) { return marks(st) != nullptr; }); });
    }
    void drop_keeps() {
        every_list(body_, [&](List& l) {
            std::erase_if(l, [&](Node* st) {
                const auto* e = ir::get<ir::ExprStmt>(st);
                const auto* c = e != nullptr && e->expr != nullptr ? ir::get<ir::Call>(under(e->expr)) : nullptr;
                const std::string* to = c == nullptr ? nullptr : c->target != nullptr ? name_of(c->target) : c->sym ? &c->sym->name : nullptr;
                if (to == nullptr || *to != tries::kKeeps) return false;
                for (Node* a : c->args)
                    for (Node* n : ir::walk(a))
                        if (ir::is<ir::Name>(n) && name_of(n) != nullptr) kept_.insert(*name_of(n));
                return true;
            });
        });
    }

    struct Ways {
        std::size_t handler = 0;
        List yes, no;
    };
    std::optional<Ways> asks(Node* st, const Marker& m) const {   // `if (iRam00500004 != 0) { the catch } else { the try }`
        auto* i = ir::get<ir::If>(st);
        auto* b = i != nullptr && i->cond != nullptr ? ir::get<ir::Binary>(under(i->cond)) : nullptr;
        if (b == nullptr || (b->op != "==" && b->op != "!=")) return std::nullopt;
        const Cell* c = cell_of(under(b->left));
        if (c == nullptr || c->what != What::Asks || c->marker != &m || !ir::is<ir::Lit>(under(b->right)) || always(b->right)) return std::nullopt;
        Ways out{c->handler, list_of(i->then), list_of(i->orelse)};
        if (b->op == "==") std::swap(out.yes, out.no);
        return out;
    }
    // `goto L;` alone, to code nothing else goes to: that code.
    List in_place(List way) {
        List said;
        std::ranges::copy_if(way, std::back_inserter(said), [](Node* st) { return !noise(st); });
        const auto* to = said.size() == 1 ? ir::get<ir::Goto>(said[0]) : nullptr;
        if (to == nullptr || !to->label) return way;
        const std::string label = *to->label;
        const auto goes = [&](Node* n) {
            const auto* g = ir::get<ir::Goto>(n);
            return g != nullptr && g->label == label;
        };
        if (std::ranges::count_if(walk(), goes) != 1) return way;
        bool found = false;
        every_list(body_, [&](List& l) {
            const auto at = std::ranges::find_if(l, [&](Node* st) {
                const auto* lb = ir::get<ir::Labeled>(st);
                return lb != nullptr && lb->label == label;
            });
            if (at == l.end() || found) return;
            List before(l.begin(), at), code(at, l.end());
            if (!leaves(before) || !leaves(code)) return;
            found = true;
            way = list_of(ir::get<ir::Labeled>(code[0])->body);
            way.insert(way.end(), code.begin() + 1, code.end());
            l.erase(at, l.end());
        });
        return way;
    }

    void scan(List& list) {
        for (std::size_t i = 0; i < list.size() && why_.empty(); ++i) {
            const Cell* c = marks(list[i]);
            if (c != nullptr && c->what == What::Begins) i = statement(list, i, *c->marker);
            else lists(list[i], [&](List& l) { scan(l); });
        }
    }

    struct Way {   // to a catch, and what it does
        List code;
        std::optional<std::size_t> joins;   // which of `after` it goes on at (none: what follows the whole list, or it leaves)
    };
    bool takes_object(Node* st) const {
        const auto* a = assignment(st);
        const Cell* c = a != nullptr ? cell_of(under(a->value)) : nullptr;
        return c != nullptr && c->what == What::Object;
    }

    // The statement of the `try` that begins at list[i], in place of what was there; where it is.
    std::size_t statement(List& list, std::size_t i, const Marker& m) {
        std::vector<std::optional<Way>> catches(frame_.tries[m.block].handlers.size());
        List tried(list.begin() + offset(i) + 1, list.end()), early;
        std::vector<List> after;   // (what follows the ways to a catch, the outermost first)
        for (;;) {
            std::size_t j = 0;   // (a register given the object before it is asked)
            while (j < tried.size() && (noise(tried[j]) || takes_object(tried[j]))) ++j;
            std::optional<Ways> w = j < tried.size() ? asks(tried[j], m) : std::nullopt;
            if (!w) break;
            early.insert(early.end(), tried.begin(), tried.begin() + offset(j));
            List rest(tried.begin() + offset(j) + 1, tried.end());
            Way way{in_place(std::move(w->yes)), std::nullopt};
            if (leaves(way.code)) {
                w->no.insert(w->no.end(), rest.begin(), rest.end());
            } else if (leaves(w->no)) {   // (what follows is the catch's alone, up to where the `try` ends for it)
                const std::size_t end = end_of(rest, m.block);
                way.code.insert(way.code.end(), rest.begin(), rest.begin() + offset(end));
                if (end < rest.size()) {
                    way.joins = after.size();
                    after.emplace_back(rest.begin() + offset(end) + 1, rest.end());
                }
            } else {
                way.joins = after.size();
                after.push_back(std::move(rest));
            }
            catches[w->handler] = std::move(way);
            tried = std::move(w->no);
        }
        if (std::ranges::any_of(catches, [](const auto& c) { return !c.has_value(); })) {
            why_ = "a catch the decompiler has nowhere";
            return i;
        }
        List behind;   // (what the `try` alone goes on to)
        if (const std::size_t end = end_of(tried, m.block); end < tried.size()) {
            behind.assign(tried.begin() + offset(end) + 1, tried.end());
            tried.resize(end);
        }
        if (!after.empty() && leaves(behind) && written(behind) == written(after.back())) behind.clear();
        const bool joined = std::ranges::any_of(catches, [](auto& c) { return !leaves(c->code); });
        if (joined && !nothing(behind) && !leaves(behind) && harmless(behind)) {
            tried.insert(tried.end(), behind.begin(), behind.end());
            behind.clear();
        }
        std::vector<List> parts{std::move(behind)};
        for (List& l : after | std::views::reverse) parts.push_back(std::move(l));
        const std::size_t count = parts.size();
        for (auto& c : catches) {
            const std::size_t to = c->joins ? count - 1 - *c->joins : count;
            if (leaves(c->code) || std::all_of(parts.begin(), parts.begin() + offset(to), [&](const List& l) { return nothing(l); })) continue;
            skip(c->code, parts, to);
        }
        stands_in(tried, m.block);
        ir::Try t;
        t.body = ir::make(with_.arena, ir::Block{std::move(tried)});
        for (std::size_t k = 0; k < catches.size(); ++k) {
            const Handler& h = frame_.tries[m.block].handlers[k];
            ir::Catch c;
            const ir::TypeP type = with_.type(h);
            c.sym = ir::make_sym(ir::SymKind::Local, "exception", std::nullopt, false, type);
            if ((h.adjectives & 8) != 0) c.sym->flags.emplace_back("ref");
            if (type) c.types.push_back(type);
            c.body = ir::make(with_.arena, ir::Block{std::move(catches[k]->code)});
            t.catches.push_back(ir::make(with_.arena, std::move(c)));
            caught_[m.object(k)] = {t.catches.back(), &h};
        }
        Node* made = ir::make(with_.arena, std::move(t));
        list.resize(i);
        list.insert(list.end(), early.begin(), early.end());
        const std::size_t at = list.size();
        list.push_back(made);
        for (const List& l : parts) list.insert(list.end(), l.begin(), l.end());
        lists(made, [&](List& l) { scan(l); });
        return at;
    }

    // A catch goes on behind what only the `try` goes on to: with a `return` of its own where that is all there is, else by a `goto`, which C++ allows out of a catch.
    void skip(List& code, std::vector<List>& parts, std::size_t to) {
        Node* next = nullptr;
        for (std::size_t k = to; k < parts.size() && next == nullptr; ++k)
            for (Node* st : parts[k])
                if (next == nullptr && !noise(st) && !ends(st)) next = st;
        if (const auto* r = next != nullptr ? ir::get<ir::Return>(next) : nullptr) {
            auto* last = code.empty() ? nullptr : assignment(code.back());   // (`v = E; return v;`)
            const std::string* given = r->expr != nullptr ? name_of(r->expr) : nullptr;
            if (last != nullptr && given != nullptr && ir::is<ir::Name>(under(last->target)) && is_named(last->target, *given))
                code.back() = ir::make(with_.arena, ir::Return{last->value});
            else
                code.push_back(ir::clone(with_.arena, next));
            return;
        }
        if (to >= parts.size()) parts.resize(to + 1);
        const auto* l = parts[to].empty() ? nullptr : ir::get<ir::Labeled>(parts[to].front());
        if (l == nullptr || !l->label || !l->label->starts_with("after_catch")) {
            ir::Labeled made;
            ++labels_;
            made.label = labels_ == 1 ? std::string("after_catch") : std::format("after_catch_{}", labels_);
            made.body = List{};
            parts[to].insert(parts[to].begin(), ir::make(with_.arena, std::move(made)));
            l = ir::get<ir::Labeled>(parts[to].front());
        }
        ir::Goto away;
        away.label = l->label;
        code.push_back(ir::make(with_.arena, std::move(away)));
    }

    // What stands in the `try` statement is what was in the `try`: where a way out of it ends it before, what follows there must be nothing an exception can come
    // out of (the end of an object, `return`), and it does not go on at code outside that is still in it.
    void stands_in(List& tried, std::size_t block) {
        std::set<std::string> labels;
        for (Node* st : tried)
            for (Node* n : ir::walk(st))
                if (const auto* l = ir::get<ir::Labeled>(n); l != nullptr && l->label) labels.insert(*l->label);
        const std::function<void(List&, bool)> check = [&](List& l, bool fine) {
            bool over = false;
            for (std::size_t k = 0; k < l.size() && why_.empty(); ++k) {
                over = over || ends(l[k], block);
                if (const auto* g = ir::get<ir::Goto>(l[k]); g != nullptr && !over && g->label && !labels.contains(*g->label)) why_ = "its try goes on at code elsewhere";
                List rest(l.begin() + offset(k) + 1, l.end());
                const bool harms_nothing = harmless(rest) && (leaves(rest) || fine);
                if (ends(l[k], block) && !harms_nothing) why_ = "code after the end of a try would stand in it";
                const bool again = ir::is<ir::While>(l[k]) || ir::is<ir::DoWhile>(l[k]) || ir::is<ir::For>(l[k]);
                lists(l[k], [&](List& inner) { check(inner, harms_nothing && !again); });
            }
        };
        check(tried, true);
    }

    // What the catch is given: the object by its name, and the variables that are only ever it by that name too.
    void object(Va cell, Node& node, const Handler& h) {
        auto* c = ir::get<ir::Catch>(&node);
        List& code = ir::get<ir::Block>(c->body)->stmts;
        const auto is = [&](Node* n) {
            const Cell* x = cell_of(n);
            return x != nullptr && x->what == What::Object && x->marker->object(x->handler) == cell;
        };
        std::set<Node*> inside;
        for (Node* st : code)
            for (Node* n : ir::walk(st)) inside.insert(n);
        List early;   // (read by the decompiler before the `try`: nothing but the catch has a use for it)
        every_list(body_, [&](List& l) {
            std::erase_if(l, [&](Node* st) {
                const auto* a = inside.contains(st) ? nullptr : assignment(st);
                if (a == nullptr || !is(under(a->value))) return false;
                early.push_back(st);
                return true;
            });
        });
        code.insert(code.begin(), early.begin(), early.end());
        const ir::TypeP type = c->sym->type;
        const bool by_reference = (h.adjectives & 8) != 0;
        for (Node* st : code)
            for (Node* n : ir::walk(st)) {
                if (!is(n)) continue;
                if (!type) {
                    why_ = "a catch of everything that reads its object";
                    return;
                }
                if (!by_reference) {
                    n->kind = ir::Name{c->sym};
                    n->type = type;
                    continue;
                }
                ir::Unary place;   // (a reference holds the object's address: as a pointer to bytes, so that what is added to it is bytes)
                place.op = "&";
                place.x = ir::make(with_.arena, ir::Name{c->sym}, type);
                ir::Cast as;
                as.x = ir::make(with_.arena, std::move(place), ir::pointer_to(type));
                if (!n->type || !std::holds_alternative<ir::PtrType>(n->type->body)) n->type = ir::pointer_to(ir::class_type("uint1"));
                n->kind = std::move(as);
            }
        while (!by_reference && copy_gone(code, *c)) {}
    }
    // `v = exception;`, where v is given nothing else and only the catch says it: v is the exception.
    bool copy_gone(List& code, const ir::Catch& c) {
        for (std::size_t k = 0; k < code.size(); ++k) {
            const auto* a = assignment(code[k]);
            const auto* v = a != nullptr ? ir::get<ir::Name>(under(a->target)) : nullptr;
            if (v == nullptr || !v->sym || v->sym->kind != ir::SymKind::Local || !ir::is<ir::Name>(under(a->value)) || !is_named(a->value, c.sym->name)) continue;
            const std::string name = v->sym->name;
            List own;
            for (Node* st : code)
                for (Node* n : ir::walk(st)) own.push_back(n);
            const std::set<Node*> mine(own.begin(), own.end());
            std::size_t given = 0;
            bool other = false;
            for (Node* n : walk()) {
                if (const auto* as = ir::get<ir::Assign>(n); as != nullptr && as->target != nullptr && ir::is<ir::Name>(under(as->target)) && is_named(as->target, name)) ++given;
                if (const auto* nm = ir::get<ir::Name>(n); nm != nullptr && nm->sym && nm->sym->name == name && !mine.contains(n)) other = true;
                if (const auto* at = ir::get<ir::AddressOf>(n); at != nullptr && at->sym && at->sym->name == name) other = true;
                if (const auto* u = ir::get<ir::Unary>(n); u != nullptr && (u->op == "&" || u->op == "++" || u->op == "--") && u->x != nullptr && is_named(u->x, name)) other = true;
            }
            if (given != 1 || other) continue;
            code.erase(code.begin() + offset(k));
            for (Node* n : own)
                if (ir::is<ir::Name>(n) && is_named(n, name)) {
                    n->kind = ir::Name{c.sym};
                    n->type = c.sym->type;
                }
            std::erase_if(body_, [&](Node* st) {
                const auto* l = ir::get<ir::Local>(st);
                return l != nullptr && l->sym && l->sym->name == name;
            });
            return true;
        }
        return false;
    }

    // A variable whose address was only given to kKeeps is an array to the decompiler, as big as the room to the next one; only its first element is ever said.
    void scalars() {
        for (const std::string& name : kept_) {
            ir::Local* declared = nullptr;
            ir::TypeP element;
            List first;
            std::set<Node*> known;
            bool other = false;
            const List all = walk();
            for (Node* n : all) {
                if (auto* l = ir::get<ir::Local>(n); l != nullptr && l->sym && l->sym->name == name && l->init == nullptr && l->type)
                    if (const auto* a = std::get_if<ir::ArrayType>(&l->type->body)) {
                        declared = l;
                        element = a->elem;
                    }
                const auto* ix = ir::get<ir::Index>(n);
                if (ix == nullptr || !ir::is<ir::Name>(ix->arr) || !is_named(ix->arr, name)) continue;
                const List at = ir::statements(ix->index);
                const auto* lit = at.size() == 1 ? ir::get<ir::Lit>(under(at[0])) : nullptr;
                const auto* k = lit != nullptr ? std::get_if<std::int64_t>(&lit->value) : nullptr;
                if (k == nullptr || *k != 0) continue;
                first.push_back(n);
                known.insert(ix->arr);
            }
            for (Node* n : all) {
                if (ir::is<ir::Name>(n) && is_named(n, name) && !known.contains(n)) other = true;
                if (const auto* at = ir::get<ir::AddressOf>(n); at != nullptr && at->sym && at->sym->name == name) other = true;
            }
            if (declared == nullptr || !element || first.empty() || other) continue;
            const ir::SymP sym = ir::make_sym(declared->sym->kind, name, declared->sym->owner, false, element);
            declared->sym = sym;
            declared->type = element;
            for (Node* n : first) {
                n->kind = ir::Name{sym};
                n->type = element;
            }
        }
    }

    List& body_;
    const Frame& frame_;
    const Writing& with_;
    std::map<Va, Cell> cells_;
    std::map<Va, std::pair<Node*, const Handler*>> caught_;   // the catches, by the cell of their object
    std::set<std::string> kept_;
    int labels_ = 0;
    std::string why_;
};

}  // namespace

std::string write(Node* function, const Frame& frame, const Writing& with) {
    Node* tried = ir::clone(with.arena, function);
    auto* own = ir::get<ir::MethodDecl>(function);
    auto* made = ir::get<ir::MethodDecl>(tried);
    if (own == nullptr || made == nullptr) return "it has no body";
    const std::string why = Writer(*made, frame, with).run();
    if (why.empty()) own->body = std::move(made->body);
    else Writer(*own, frame, with).leave_out();
    return why;
}

}  // namespace cb::decompile::catches
