// Laws of keel_own's checkers (KEEL-075), on generated programs that borrow a lot: `u32`
// variables, a struct and an array, `&mut` and `&` reference variables rebound and reborrowed at
// random, reads, writes (of fields, elements, indexes and whole structs), writes through
// references, calls that lend or take values, and `if`s (on a bool that may be borrowed). Most are
// rejected; the law is about the ones the borrow checker accepts.
//   ALIAS-001 the borrow checker accepts => the aliasing validator accepts
#include "keel/lex.h"
#include "keel/own.h"
#include "keel/parse.h"
#include "keel/resolve.h"
#include "keel/types.h"
#include "law.h"

#include <string>
#include <vector>

namespace {

const std::vector<std::string> kInts = {"n0", "n1", "n2", "p.a", "p.b", "a[i]"};

rc::Gen<std::string> int_place() {
    return rc::gen::elementOf(kInts);
}

// One statement; `depth` bounds nesting.
// NOLINTNEXTLINE(misc-no-recursion)
rc::Gen<std::string> stmt(int depth) {
    std::vector<std::pair<int, rc::Gen<std::string>>> g = {
        {3, rc::gen::map(int_place(), [](const std::string& x) { return x + " = 1"; })},
        {3, rc::gen::map(int_place(), [](const std::string& x) { return "k = " + x; })},
        {3, rc::gen::map(rc::gen::elementOf(std::vector<std::string>{"m0", "m1"}),
                         [](const std::string& r) { return "*" + r + " = 2"; })},
        {3, rc::gen::map(rc::gen::elementOf(std::vector<std::string>{"m0", "m1", "s0", "s1"}),
                         [](const std::string& r) { return "k = *" + r; })},
        {3, rc::gen::apply(
                [](const std::string& r, const std::string& x) { return r + " = &mut " + x; },
                rc::gen::elementOf(std::vector<std::string>{"m0", "m1"}), int_place())},
        {3,
         rc::gen::apply([](const std::string& r, const std::string& x) { return r + " = &" + x; },
                        rc::gen::elementOf(std::vector<std::string>{"s0", "s1"}), int_place())},
        {2, rc::gen::map(rc::gen::elementOf(std::vector<std::string>{"m0", "m1"}),
                         [](const std::string& r) { return "bump(" + r + ")"; })},
        {2, rc::gen::map(int_place(), [](const std::string& x) { return "bump(&mut " + x + ")"; })},
        {2, rc::gen::apply(
                [](const std::string& r, const std::string& f) { return r + " = id(" + f + ")"; },
                rc::gen::elementOf(std::vector<std::string>{"s0", "s1"}),
                rc::gen::elementOf(std::vector<std::string>{"s0", "s1", "&n0", "&p.a"}))},
        // reborrows
        {2, rc::gen::apply([](const std::string& r,
                              const std::string& from) { return r + " = &mut *" + from; },
                           rc::gen::elementOf(std::vector<std::string>{"m0", "m1"}),
                           rc::gen::elementOf(std::vector<std::string>{"m0", "m1"}))},
        {2, rc::gen::apply(
                [](const std::string& r, const std::string& from) { return r + " = &*" + from; },
                rc::gen::elementOf(std::vector<std::string>{"s0", "s1"}),
                rc::gen::elementOf(std::vector<std::string>{"m0", "m1", "s0", "s1"}))},
        // a value argument; an index and a reference to it; a whole struct; a bool and its `&mut`
        {2, rc::gen::map(int_place(), [](const std::string& x) { return "k = take(" + x + ")"; })},
        {1, rc::gen::just<std::string>("i = 1")},
        {1, rc::gen::just<std::string>("q = &mut i")},
        {1, rc::gen::just<std::string>("*q = 2")},
        {1, rc::gen::just<std::string>("pp = p")},
        {1, rc::gen::just<std::string>("p = P { a: 1, b: 2 }")},
        {1, rc::gen::just<std::string>("mp = &mut p")},
        {1, rc::gen::just<std::string>("*mp = P { a: 3, b: 4 }")},
        {1, rc::gen::just<std::string>("mb = &mut b")},
        {1, rc::gen::just<std::string>("*mb = false")},
        {1, rc::gen::just<std::string>("mb = &mut bb")},
        // a value that moves (it holds a `&mut`), and a shared loan of it
        {1, rc::gen::just<std::string>("so = &on")},
        {2, rc::gen::just<std::string>("om2 = om")},
        {1, rc::gen::just<std::string>("om = None")},
        {2, rc::gen::just<std::string>("k = peek(so)")},
        {1, rc::gen::apply(
                [](const std::string& r, const std::string& from) { return r + " = " + from; },
                rc::gen::elementOf(std::vector<std::string>{"s0", "s1"}),
                rc::gen::elementOf(std::vector<std::string>{"s0", "s1"}))},
    };
    if (depth > 0) {
        g.emplace_back(2, rc::gen::apply(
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
                              rc::gen::elementOf(std::vector<std::string>{"c", "b"}),
                              rc::gen::container<std::vector<std::string>>(
                                  *rc::gen::inRange<std::size_t>(0, 3), stmt(depth - 1)),
                              rc::gen::container<std::vector<std::string>>(
                                  *rc::gen::inRange<std::size_t>(0, 3), stmt(depth - 1))));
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
                            *rc::gen::inRange<std::size_t>(1, 12), stmt(2)),
                        [](const std::vector<std::string>& body) {
                            std::string o =
                                "struct P {\n    a: u32\n    b: u32\n}\n"
                                "fn bump(x: &mut u32) {\n    *x = 1\n}\n"
                                "fn id(x: &u32) -> &u32 = x\n"
                                "fn take(x: u32) -> u32 = x\n"
                                "fn peek(o: &Option<&mut u32>) -> u32 = 0\n"
                                "fn f(c: bool) -> u32 {\n"
                                "    var n0: u32 = 0\n    var n1: u32 = 0\n    var n2: u32 = 0\n"
                                "    var p = P { a: 0, b: 0 }\n    var k: u32 = 0\n"
                                "    var m0: &mut u32 = &mut n0\n    var m1: &mut u32 = &mut n1\n"
                                "    var s0: &u32 = &n2\n    var s1: &u32 = &n2\n"
                                "    var a: [u32; 3] = [0, 0, 0]\n    var i: usize = 0\n"
                                "    var j: usize = 0\n    var q: &mut usize = &mut j\n"
                                "    var pp = P { a: 0, b: 0 }\n    var o = P { a: 0, b: 0 }\n"
                                "    var mp: &mut P = &mut o\n"
                                "    var b: bool = true\n    var bb: bool = true\n"
                                "    var mb: &mut bool = &mut b\n"
                                "    var om: Option<&mut u32> = None\n"
                                "    var om2: Option<&mut u32> = None\n"
                                "    var on: Option<&mut u32> = None\n"
                                "    var so: &Option<&mut u32> = &om\n";
                            for (const auto& s : body) {
                                o += s + "\n";
                            }
                            return o + "    k\n}\n";
                        });
}

} // namespace

LAW("ALIAS-001", "a program the borrow checker accepts, the aliasing validator accepts", [] {
    const std::string text = *program();
    ::rc::detail::log() << text;
    keel::SourceMap sm;
    keel::Interner names;
    keel::CollectingSink sink;
    keel::Arena arena;
    const keel::FileId f = sm.add("a.kl", text);
    const auto tokens = keel::lex::lex(f, sm.text(f), names, sink);
    const auto& m = keel::parse::parse(f, tokens, names, arena, sink);
    const auto r = keel::resolve::resolve(m, names, sink);
    auto t = keel::types::check(m, r, names, sink);
    RC_ASSERT(sink.reported().empty()); // the generator writes well-typed programs
    const keel::hir::Module h = keel::types::lower(m, r, names, t);
    const keel::own::Program kir = keel::own::lower(h);
    keel::own::check_borrows(kir, h, names, sink);
    const bool accepted = sink.reported().empty();
    RC_CLASSIFY(accepted, "accepted by the borrow checker");
    const auto found = keel::own::check_aliasing(kir, h);
    if (accepted) {
        for (const auto& a : found) {
            const auto at = sm.line_col(a.at.file, a.at.lo);
            ::rc::detail::log() << at.line << ":" << at.col << ": " << a.what << "\n";
        }
        RC_ASSERT(found.empty());
    } else {
        RC_CLASSIFY(!found.empty(), "rejected, and the validator finds a conflict too");
    }
});
