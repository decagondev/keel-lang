// The law of drop elaboration (KEEL-073; keel-ownership(7) DROP), on generated programs full of
// values that need dropping: locals of a type with a Drop (`N`, marked so in its HIR), a struct of
// two of them, an Option of one and a parameter; moved into calls, moved into new locals, given new
// values, borrowed (`&` and `&mut`, written through), their fields moved out and given back, made
// as temporaries (a field read, a borrow, a statement, `let _`), matched with arms that take the
// payload or ignore it, in `if`s, loops with `break` and `continue`, nested blocks, and early
// returns. Some use a value after it moved and are rejected; the law is about the ones the
// ownership pass accepts.
//   DROP-001 each owned value of an accepted program is dropped or moved exactly once on every
//            path, and never used after: the drop checker (on KIR lowered from the elaborated
//            program) finds nothing, and the elaborated program is valid HIR and KIR
#include "keel/erase.h"
#include "keel/lex.h"
#include "keel/own.h"
#include "keel/parse.h"
#include "keel/resolve.h"
#include "keel/types.h"
#include "law.h"

#include <memory>
#include <string>
#include <vector>

namespace {

const std::vector<std::string> kOwned = {"x0", "x1", "p.a", "p.b"};

rc::Gen<std::string> owned() {
    return rc::gen::elementOf(kOwned);
}

rc::Gen<std::string> one_of(std::vector<std::string> v) {
    return rc::gen::elementOf(std::move(v));
}

// One statement; `depth` bounds nesting, `in_loop` allows `break` and `continue`.
// NOLINTNEXTLINE(misc-no-recursion)
rc::Gen<std::string> stmt(int depth, bool in_loop) {
    std::vector<std::pair<int, rc::Gen<std::string>>> g = {
        {4, rc::gen::map(owned(), [](const std::string& x) { return "take(" + x + ")"; })},
        {4, rc::gen::map(owned(), [](const std::string& x) { return x + " = mk(7)"; })},
        {3, rc::gen::map(owned(), [](const std::string& x) { return "k = peek(&" + x + ")"; })},
        {2, rc::gen::map(owned(), [](const std::string& x) { return "poke(&mut " + x + ")"; })},
        {2, rc::gen::map(owned(), [](const std::string& x) { return "let y = " + x; })},
        {2, rc::gen::map(owned(), [](const std::string& x) { return "x0 = give(" + x + ")"; })},
        {1, rc::gen::just<std::string>("take(arg)")},
        {1, rc::gen::just<std::string>("takep(p)")},
        {2, rc::gen::just<std::string>("p = P { a: mk(5), b: mk(6) }")},
        {2, rc::gen::just<std::string>("k = mk(8).id")},
        {2, rc::gen::just<std::string>("k = peek(&mk(9))")},
        {1, rc::gen::just<std::string>("mk(10)\nk = 0")}, // a statement, not a block's value
        {1, rc::gen::just<std::string>("let _ = mk(11)")},
        {2, rc::gen::just<std::string>("match o {\n    Some(n) => take(n)\n    None => {}\n}")},
        {2, rc::gen::just<std::string>(
                "match o {\n    Some(_) => {\n        k = 1\n    }\n    None => {}\n}")},
        {1, rc::gen::just<std::string>(
                "match two() {\n    Both(a, _) => take(a)\n    Neither => {}\n}")},
        {2, rc::gen::just<std::string>("o = Some(mk(12))")},
        {1, rc::gen::just<std::string>("o = None")},
        {1, rc::gen::just<std::string>("if c {\n    return k\n}")},
    };
    if (in_loop) {
        g.emplace_back(1, one_of({"if d {\n    break\n}", "if d {\n    continue\n}"}));
    }
    if (depth > 0) {
        const auto body = rc::gen::container<std::vector<std::string>>(
            *rc::gen::inRange<std::size_t>(0, 3), stmt(depth - 1, in_loop));
        const auto loop_body = rc::gen::container<std::vector<std::string>>(
            *rc::gen::inRange<std::size_t>(0, 3), stmt(depth - 1, true));
        g.emplace_back(3, rc::gen::apply(
                              [](const std::string& cond, const std::vector<std::string>& a,
                                 const std::vector<std::string>& b) {
                                  std::string o = "if " + cond + " {\n";
                                  for (const auto& s : a) {
                                      o += s + "\n";
                                  }
                                  o += "} else {\n";
                                  for (const auto& s : b) {
                                      o += s + "\n";
                                  }
                                  return o + "}";
                              },
                              one_of({"c", "d"}), body, body));
        g.emplace_back(2, rc::gen::map(loop_body, [depth](const std::vector<std::string>& b) {
                           const std::string i = "i" + std::to_string(depth);
                           std::string o = "var " + i + ": u8 = 0\nwhile " + i +
                                           " < 2\n    decreases 2 - " + i + "\n{\n" + i + " = " +
                                           i + " + 1\n";
                           for (const auto& s : b) {
                               o += s + "\n";
                           }
                           return o + "}";
                       }));
        g.emplace_back(1, rc::gen::map(body, [](const std::vector<std::string>& b) {
                           std::string o = "{\n";
                           for (const auto& s : b) {
                               o += s + "\n";
                           }
                           return o + "}";
                       }));
    }
    int total = 0;
    for (const auto& [w, _] : g) {
        total += w;
    }
    return rc::gen::mapcat(rc::gen::inRange(0, total), [g](int roll) {
        for (const auto& [w, gen] : g) {
            if (roll < w) {
                return gen;
            }
            roll -= w;
        }
        return g.back().second;
    });
}

rc::Gen<std::string> program() {
    return rc::gen::map(rc::gen::container<std::vector<std::string>>(
                            *rc::gen::inRange<std::size_t>(1, 10), stmt(2, false)),
                        [](const std::vector<std::string>& body) {
                            std::string o = "struct N {\n    id: u8\n}\n"
                                            "struct P {\n    a: N\n    b: N\n}\n"
                                            "enum Two {\n    Both(N, N)\n    Neither\n}\n"
                                            "fn mk(i: u8) -> N = N { id: i }\n"
                                            "fn take(n: N) {}\n"
                                            "fn takep(p: P) {}\n"
                                            "fn peek(n: &N) -> u8 = n.id\n"
                                            "fn poke(n: &mut N) {\n    *n = mk(9)\n}\n"
                                            "fn give(n: N) -> N = n\n"
                                            "fn two() -> Two = Both(mk(1), mk(2))\n"
                                            "fn f(c: bool, d: bool, arg: N) -> u8 {\n"
                                            "    var x0 = mk(0)\n    var x1 = mk(1)\n"
                                            "    var p = P { a: mk(2), b: mk(3) }\n"
                                            "    var o: Option<N> = Some(mk(4))\n"
                                            "    var k: u8 = 0\n";
                            for (const auto& s : body) {
                                o += s + "\n";
                            }
                            return o + "    k\n}\n";
                        });
}

// Checks and lowers the program, marks `N` as a type with a `drop` (as `impl Drop for N` would,
// without std.core: compiling std for each case would cost more than the case), then runs the
// ownership pass. Accepted: the exec program erased and elaborated, as `keel build` does.
struct Compiled {
    keel::SourceMap sm;
    keel::Interner names;
    keel::CollectingSink sink;
    keel::Arena arena;
    keel::hir::Module hir;
    keel::hir::Module exec;
    bool accepted = false;
};

std::unique_ptr<Compiled> compile(const std::string& text) {
    auto c = std::make_unique<Compiled>();
    const keel::FileId f = c->sm.add("a.kl", text);
    const auto tokens = keel::lex::lex(f, c->sm.text(f), c->names, c->sink);
    const auto& m = keel::parse::parse(f, tokens, c->names, c->arena, c->sink);
    const auto r = keel::resolve::resolve(m, c->names, c->sink);
    auto t = keel::types::check(m, r, c->names, c->sink);
    RC_ASSERT(c->sink.reported().empty()); // the generator writes well-typed programs
    c->hir = keel::types::lower(m, r, c->names, t);
    for (auto& [def, adt] : c->hir.adts) {
        if (c->names.str(adt.name) == "N") {
            adt.drop = def;
        }
    }
    const keel::own::Program kir = keel::own::lower(c->hir);
    keel::own::check_moves(kir, c->hir, c->names, c->sink);
    keel::own::check_borrows(kir, c->hir, c->names, c->sink);
    c->accepted = c->sink.reported().empty();
    if (c->accepted) {
        c->exec = keel::erase::erase(c->hir);
        keel::own::elaborate_drops(c->exec);
    }
    return c;
}

// What the checks find in the elaborated program (none, if the law holds).
std::vector<std::string> drop_problems(const Compiled& c) {
    std::vector<std::string> found = keel::hir::validate(c.exec);
    const keel::own::Program kir = keel::own::lower(c.exec);
    for (std::string& f : keel::own::validate(kir, c.exec)) {
        found.push_back(std::move(f));
    }
    for (std::string& f : keel::own::check_drops(kir, c.exec, c.names)) {
        found.push_back(std::move(f));
    }
    for (const std::string& f : found) {
        ::rc::detail::log() << f << "\n";
    }
    return found;
}

} // namespace

LAW("DROP-001", "each owned value is dropped or moved exactly once on every path", [] {
    const std::string text = *program();
    ::rc::detail::log() << text;
    const auto c = compile(text);
    RC_CLASSIFY(c->accepted, "accepted by the ownership pass");
    if (c->accepted) {
        RC_ASSERT(drop_problems(*c).empty());
    }
});
