// Laws of keel_resolve (KEEL-020), on generated modules (tests/harness/ast_gen.h).
//   RES-001  resolution does not depend on the order of items in a module
//   RES-002  every name is resolved, declared, deferred or reported (N0001, N0007), never two of
//   these
//   RES-003  resolution does not depend on the order of a package's modules (KEEL-025)
#include "ast_gen.h"
#include "keel/fmt.h"
#include "keel/lex.h"
#include "keel/parse.h"
#include "keel/resolve.h"
#include "law.h"

#include <algorithm>
#include <cctype>
#include <map>
#include <random>
#include <set>
#include <string>
#include <vector>

namespace {

using keel::resolve::Resolution;

// What a use refers to, comparable across two resolutions of the same nodes: the declaring node, or
// for built-in names (no node) the name itself.
std::string target(const Resolution& r, const keel::resolve::Use& u, const keel::Interner& names) {
    if (u.deferred) {
        return "deferred";
    }
    if (!u.def.valid()) {
        return "defined twice";
    }
    const auto& d = r.defs[u.def];
    if (d.decl != nullptr) {
        return "node " + std::to_string(reinterpret_cast<std::uintptr_t>(
                             d.decl)); // NOLINT(*-reinterpret-cast)
    }
    return std::string(kind_name(d.kind)) + " " + std::string(names.str(d.name));
}

std::multiset<std::string> codes(const keel::CollectingSink& sink) {
    std::multiset<std::string> out;
    for (const auto& d : sink.reported()) {
        out.insert(std::string(keel::code_name(d.code)));
    }
    return out;
}

bool name_like(const keel::ast::NodeInfo& n) {
    const auto ident = [](const std::string& s) {
        return !s.empty() && (std::isalpha(static_cast<unsigned char>(s[0])) != 0 || s[0] == '_') &&
               s != "_" && s != "literal" && s != "never";
    };
    // depth 1 is an item: `type Port = ...` is walked as kind "type" too, but declares, not uses
    return n.depth > 1 && (n.kind == "name" || n.kind == "struct-lit" || n.kind == "self" ||
                           ((n.kind == "type" || n.kind == "pattern") && ident(n.label)));
}

} // namespace

LAW("RES-001", "resolution does not depend on the order of items in a module", [] {
    const auto items = *ast_gen::gen_module();
    const auto seed = *rc::gen::arbitrary<unsigned>();
    keel::Arena arena;
    keel::Interner names;
    const keel::ast::Module& a = ast_gen::build(items, arena, names);
    std::vector<const keel::ast::Item*> order(a.items.begin(), a.items.end());
    std::mt19937 rng(seed);
    std::shuffle(order.begin(), order.end(), rng);
    keel::ast::Module b = a; // the same item nodes, another order
    b.items = order;
    keel::CollectingSink sink_a;
    keel::CollectingSink sink_b;
    const Resolution ra = keel::resolve::resolve(a, names, sink_a);
    const Resolution rb = keel::resolve::resolve(b, names, sink_b);
    ::rc::detail::log() << keel::fmt::print(a, names, "") << "-- shuffled:\n"
                        << keel::fmt::print(b, names, "");
    for (const auto& d : sink_a.reported()) {
        ::rc::detail::log() << "a: " << keel::code_name(d.code) << " " << d.message << "\n";
    }
    for (const auto& d : sink_b.reported()) {
        ::rc::detail::log() << "b: " << keel::code_name(d.code) << " " << d.message << "\n";
    }
    RC_ASSERT(codes(sink_a) == codes(sink_b));
    RC_ASSERT(ra.uses.size() == rb.uses.size());
    RC_ASSERT(ra.decls.size() == rb.decls.size());
    for (const auto& [node, use] : ra.uses) {
        const auto* other = rb.use_of(node);
        RC_ASSERT(other != nullptr);
        RC_ASSERT(target(ra, use, names) == target(rb, *other, names));
    }
    for (const auto& [node, id] : ra.decls) {
        RC_ASSERT(rb.decl_of(node).valid());
    }
});

LAW("RES-002", "every name is resolved, declared, deferred or reported, and never two of these",
    [] {
        const auto items = *ast_gen::gen_module();
        keel::Arena arena;
        keel::Interner names;
        const std::string text = keel::fmt::print(ast_gen::build(items, arena, names), names, "");
        keel::SourceMap sm;
        const keel::FileId f = sm.add("res.kl", text);
        keel::Interner names2;
        keel::CollectingSink sink;
        keel::Arena arena2;
        const auto tokens = keel::lex::lex(f, sm.text(f), names2, sink);
        const keel::ast::Module& m = keel::parse::parse(f, tokens, names2, arena2, sink);
        RC_PRE(sink.error_count() ==
               0); // PARSE-001 says printed trees parse; this law starts there
        const Resolution r = keel::resolve::resolve(m, names2, sink);
        ::rc::detail::log() << text;
        for (const auto& d : sink.reported()) {
            ::rc::detail::log() << keel::code_name(d.code) << " @" << d.primary->lo << " "
                                << d.message << "\n";
        }
        std::set<std::uint32_t> resolved;
        std::set<std::uint32_t> declared;
        std::set<std::uint32_t> reported;
        for (const auto& [node, use] : r.uses) {
            resolved.insert(use.span.lo);
        }
        for (const auto& d : r.defs.all()) {
            if (d.span.hi > d.span.lo) {
                declared.insert(d.span.lo);
            }
        }
        for (const auto& d : sink.reported()) {
            if (d.code == keel::Code::N0001 || d.code == keel::Code::N0007) {
                reported.insert(d.primary->lo);
            }
        }
        for (const auto lo : resolved) {
            RC_ASSERT(!reported.contains(lo)); // a name is never both resolved and unknown
        }
        // A name-like node is fine if a use, a declaration or an N0001/N0007 starts within the path
        // as written: `Shape.Rect` records its use, or its N0001, at `Rect`. The text is canonical,
        // so the label's path (before any `<`, `(` or `{`) has the source's length.
        const auto within = [](const std::set<std::uint32_t>& at, std::uint32_t lo,
                               std::uint32_t hi) {
            const auto it = at.lower_bound(lo);
            return it != at.end() && *it < hi;
        };
        keel::ast::walk(m, names2, [&](const keel::ast::NodeInfo& n) {
            if (name_like(n)) {
                const std::uint32_t lo = n.span.lo;
                const auto path_len = static_cast<std::uint32_t>(
                    std::max<std::size_t>(n.label.find_first_of("<({") == std::string::npos
                                              ? n.label.size()
                                              : n.label.find_first_of("<({"),
                                          n.kind == "self" ? 4 : 1));
                ::rc::detail::log() << n.kind << " " << n.label << " @" << lo << "\n";
                RC_ASSERT(within(resolved, lo, lo + path_len) || declared.contains(lo) ||
                          within(reported, lo, lo + path_len));
            }
        });
    });

// RES-003 (KEEL-025): a package of 2 to 4 modules, as text: each defines some of f, g and h (pub or
// not) and imports others whole or by name, which makes cycles, private names, unknown modules and
// duplicates as often as clean packages. Resolving the modules in another order must give the
// same diagnostics at the same places, and every use the same definition.
namespace {

std::string gen_module_text(std::size_t count) {
    const std::vector<std::string> fns{"f", "g", "h"};
    std::string t;
    for (std::size_t other = 0; other < count; ++other) {
        const auto how = *rc::gen::inRange(0, 4); // none, whole, by name, an unknown module
        const std::string name = "m" + std::to_string(other);
        if (how == 1) {
            t += "use " + name + "\n";
        } else if (how == 2) {
            t += "use " + name + ".{" + *rc::gen::elementOf(fns) + "}\n";
        } else if (how == 3 && other == 0) {
            t += "use nowhere\n";
        }
    }
    for (const std::string& f : fns) {
        const auto how = *rc::gen::inRange(0, 3); // absent, private, pub
        if (how == 0) {
            continue;
        }
        const std::string callee = *rc::gen::elementOf(
            std::vector<std::string>{"1", "f()", "g()", "m0.f()", "m1.g()", "m2.h()"});
        t += std::string(how == 2 ? "pub " : "") + "fn " + f +
             "() -> u32 = " + (callee == "1" ? callee : callee + " + 0") + "\n";
    }
    return t;
}

// Each diagnostic as code, place and message: comparable across two runs.
std::multiset<std::string> placed(const keel::CollectingSink& s) {
    std::multiset<std::string> out;
    for (const auto& d : s.reported()) {
        const keel::Span at = d.primary.value_or(keel::Span{});
        out.insert(std::string(keel::code_name(d.code)) + " " + std::to_string(at.file.raw()) +
                   ":" + std::to_string(at.lo) + " " + d.message);
    }
    return out;
}

} // namespace

LAW("RES-003", "resolution does not depend on the order of the modules", [] {
    const auto count = *rc::gen::inRange<std::size_t>(2, 5);
    keel::SourceMap sources;
    keel::Interner names;
    keel::Arena arena;
    keel::CollectingSink parse_sink;
    std::vector<keel::resolve::Unit> units;
    for (std::size_t m = 0; m < count; ++m) {
        const std::string text = gen_module_text(count);
        const keel::FileId file = sources.add("m" + std::to_string(m) + ".kl", text);
        const auto tokens = keel::lex::lex(file, sources.text(file), names, parse_sink);
        units.push_back(
            {"m" + std::to_string(m), &keel::parse::parse(file, tokens, names, arena, parse_sink)});
        ::rc::detail::log() << "-- m" << m << ":\n" << text;
    }
    RC_PRE(parse_sink.error_count() == 0U);
    std::vector<keel::resolve::Unit> shuffled = units;
    std::mt19937 rng(*rc::gen::arbitrary<unsigned>());
    std::shuffle(shuffled.begin(), shuffled.end(), rng);
    keel::CollectingSink sink_a;
    keel::CollectingSink sink_b;
    const Resolution ra = keel::resolve::resolve(units, names, sink_a);
    const Resolution rb = keel::resolve::resolve(shuffled, names, sink_b);
    RC_ASSERT(placed(sink_a) == placed(sink_b));
    RC_ASSERT(ra.uses.size() == rb.uses.size());
    for (const auto& [node, use] : ra.uses) {
        const auto* other = rb.use_of(node);
        RC_ASSERT(other != nullptr);
        RC_ASSERT(target(ra, use, names) == target(rb, *other, names));
    }
});
