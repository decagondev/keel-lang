// Laws of keel_types (KEEL-021), on generated well-typed programs (tests/harness/typed_gen.h).
//   TC-001  a well-typed program checks with no diagnostics, and its body has the declared type
//   TC-002  one value of the wrong type gives exactly one diagnostic, and it is T0001
//   MODE-001 one ghost or spec value in compiled code gives exactly one diagnostic, and it is T0010
//   TY-001  no exec expression depends on a ghost or spec one, except where T0010 says so
//   HIR-001 every accepted program lowers to HIR the validator accepts, with no opaque W1 node
//   ERASE-001 erasing it leaves no ghost or spec residue, and still valid HIR
//   KIR-001 it lowers to KIR the validator accepts: one body per exec function, every block
//           reachable and terminated, storage balanced on every path
#include "keel/erase.h"
#include "keel/lex.h"
#include "keel/own.h"
#include "keel/parse.h"
#include "keel/resolve.h"
#include "keel/types.h"
#include "law.h"
#include "typed_gen.h"

#include <algorithm>
#include <string>
#include <vector>

namespace {

struct Run {
    keel::SourceMap sm;
    keel::Interner names;
    keel::CollectingSink sink;
    keel::Arena arena;
    const keel::ast::Module* module = nullptr;
    keel::resolve::Resolution r;
    keel::types::Typing t;
};

void run(Run& out, const std::string& text) {
    const keel::FileId f = out.sm.add("tc.kl", text);
    const auto tokens = keel::lex::lex(f, out.sm.text(f), out.names, out.sink);
    out.module = &keel::parse::parse(f, tokens, out.names, out.arena, out.sink);
    out.r = keel::resolve::resolve(*out.module, out.names, out.sink);
    out.t = keel::types::check(*out.module, out.r, out.names, out.sink);
    for (const auto& d : out.sink.reported()) {
        ::rc::detail::log() << keel::code_name(d.code) << " @" << d.primary->lo << " " << d.message
                            << "\n";
    }
}

} // namespace

LAW("TC-001", "a well-typed program checks with no diagnostics, and its body has the declared type",
    [] {
        const auto p = *typed_gen::program();
        ::rc::detail::log() << p.text;
        Run r;
        run(r, p.text);
        RC_ASSERT(r.sink.reported().empty());
        const auto& f = keel::ast::as<keel::ast::FnItem>(*r.module->items.back());
        const auto body = r.t.type_of(*f.body);
        RC_ASSERT(body.has_value());
        RC_ASSERT(r.t.types.name(*body) == std::string(typed_gen::name(p.ret)));
    });

LAW("TC-002", "one value of the wrong type gives exactly one diagnostic, and it is T0001", [] {
    const auto p = *typed_gen::program();
    RC_PRE(!p.leaves.empty());
    const auto& leaf = p.leaves[*rc::gen::inRange<std::size_t>(0, p.leaves.size())];
    const std::string wrong = leaf.ty == typed_gen::Ty::Bool ? "7u8" : "true";
    const std::string text =
        p.text.substr(0, leaf.pos) + wrong + p.text.substr(leaf.pos + leaf.len);
    ::rc::detail::log() << text;
    Run r;
    run(r, text);
    RC_ASSERT(r.sink.reported().size() == 1U);
    RC_ASSERT(r.sink.reported()[0].code == keel::Code::T0001);
});

LAW("MODE-001",
    "one ghost or spec value in compiled code gives exactly one diagnostic, and it is T0010", [] {
        const auto p = *typed_gen::program();
        RC_PRE(!p.leaves.empty());
        const auto& leaf = p.leaves[*rc::gen::inRange<std::size_t>(0, p.leaves.size())];
        const std::string value = *rc::gen::arbitrary<bool>() ? typed_gen::ghost_of(leaf.ty)
                                                              : typed_gen::spec_of(leaf.ty);
        const std::string text =
            p.text.substr(0, leaf.pos) + value + p.text.substr(leaf.pos + leaf.len);
        ::rc::detail::log() << text;
        Run r;
        run(r, text);
        RC_ASSERT(r.sink.reported().size() == 1U);
        RC_ASSERT(r.sink.reported()[0].code == keel::Code::T0010);
    });

LAW("TY-001", "no exec expression depends on a ghost or spec one, except where T0010 says so", [] {
    const auto p = *typed_gen::program();
    RC_PRE(!p.leaves.empty());
    // put a ghost or spec value at up to three leaves; each one is a dependency T0010 must name
    std::string text = p.text;
    std::vector<typed_gen::Leaf> picks;
    for (int i = 0; i < 3; ++i) {
        picks.push_back(p.leaves[*rc::gen::inRange<std::size_t>(0, p.leaves.size())]);
    }
    std::sort(picks.begin(), picks.end(),
              [](const auto& a, const auto& b) { return a.pos > b.pos; });
    picks.erase(std::unique(picks.begin(), picks.end(),
                            [](const auto& a, const auto& b) { return a.pos == b.pos; }),
                picks.end());
    for (const auto& leaf : picks) { // back to front, so earlier positions stay valid
        text = text.substr(0, leaf.pos) + typed_gen::ghost_of(leaf.ty) +
               text.substr(leaf.pos + leaf.len);
    }
    ::rc::detail::log() << text;
    Run r;
    run(r, text);
    const auto violations = keel::types::mode_violations(*r.module, r.t);
    RC_ASSERT(violations.size() == picks.size());
    for (const auto* v : violations) {
        bool named = false;
        for (const auto& d : r.sink.reported()) {
            named = named || (d.code == keel::Code::T0010 && d.primary->lo == v->span.lo &&
                              d.primary->hi == v->span.hi);
        }
        RC_ASSERT(named);
    }
});

LAW("HIR-001", "every accepted program lowers to HIR the validator accepts, with no opaque W1 node",
    [] {
        const auto p = *typed_gen::program();
        ::rc::detail::log() << p.text;
        Run r;
        run(r, p.text);
        RC_PRE(r.sink.reported().empty()); // TC-001 says these are accepted
        const keel::hir::Module h = keel::types::lower(*r.module, r.r, r.names, r.t);
        std::size_t opaque = 0;
        const auto problems = keel::hir::validate(h, &opaque);
        for (const auto& problem : problems) {
            ::rc::detail::log() << problem << "\n";
        }
        RC_ASSERT(problems.empty());
        RC_ASSERT(opaque == 0U); // the generator writes only W1, which HIR lowers completely
        RC_ASSERT(h.functions.size() == 8U);
    });

LAW("KIR-001",
    "every accepted program lowers to KIR the validator accepts, one body per exec function", [] {
        const auto p = *typed_gen::program();
        ::rc::detail::log() << p.text;
        Run r;
        run(r, p.text);
        RC_PRE(r.sink.reported().empty());
        const keel::hir::Module h = keel::types::lower(*r.module, r.r, r.names, r.t);
        const keel::own::Program kir = keel::own::lower(h);
        for (const auto& problem : keel::own::validate(kir, h)) {
            ::rc::detail::log() << problem << "\n";
            RC_FAIL("malformed KIR");
        }
        const auto exec = static_cast<std::size_t>(
            std::count_if(h.functions.begin(), h.functions.end(), [](const keel::hir::Function& f) {
                return f.mode == keel::hir::Mode::Exec;
            }));
        RC_ASSERT(kir.bodies.size() == exec);
    });

LAW("ERASE-001",
    "erasing a lowered program leaves no ghost or spec residue, and HIR the validator accepts", [] {
        const auto p = *typed_gen::program();
        ::rc::detail::log() << p.text;
        Run r;
        run(r, p.text);
        RC_PRE(r.sink.reported().empty());
        const keel::hir::Module h = keel::types::lower(*r.module, r.r, r.names, r.t);
        const keel::hir::Module exec = keel::erase::erase(h);
        const auto residue = keel::erase::residue(exec);
        for (const auto& line : residue) {
            ::rc::detail::log() << line << "\n";
        }
        RC_ASSERT(residue.empty());
        RC_ASSERT(keel::hir::validate(exec).empty());
        // Only exec functions survive, all of them, in order.
        std::vector<keel::DefId> kept;
        for (const auto& f : h.functions) {
            if (f.mode == keel::hir::Mode::Exec) {
                kept.push_back(f.def);
            }
        }
        RC_ASSERT(exec.functions.size() == kept.size());
        for (std::size_t i = 0; i < kept.size(); ++i) {
            RC_ASSERT(exec.functions[i].def == kept[i]);
        }
    });
