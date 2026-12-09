// Law PARSE-001 (KEEL-014): for every generated well-formed tree a, parse(print(a)) ≅ a, with no
// diagnostics, and printing the parsed tree gives the same text again (the printer is stable, the
// seed of keel fmt's `fmt(fmt(x)) == fmt(x)`).
#include "ast_equiv.h"
#include "ast_gen.h"
#include "keel/fmt.h"
#include "keel/parse.h"
#include "law.h"

#include <string>

LAW("PARSE-001",
    "parse(print(a)) is equivalent to a, without diagnostics, and printing it again is stable", [] {
        const auto items = *ast_gen::gen_module();
        keel::Arena arena;
        keel::Interner names;
        const keel::ast::Module& a = ast_gen::build(items, arena, names);
        const std::string text = keel::fmt::print(a, names, "");
        RC_LOG() << text;

        keel::SourceMap sm;
        const keel::FileId f = sm.add("rt.kl", text);
        keel::Interner names2;
        keel::CollectingSink sink;
        keel::Arena arena2;
        const auto tokens = keel::lex::lex(f, sm.text(f), names2, sink);
        const keel::ast::Module& b = keel::parse::parse(f, tokens, names2, arena2, sink);
        for (const auto& d : sink.reported()) {
            RC_LOG() << keel::code_name(d.code) << " " << d.message << "\n";
        }
        RC_ASSERT(sink.reported().empty());
        RC_ASSERT(ast_equiv::structure(b, names2) == ast_equiv::structure(a, names));
        RC_ASSERT(keel::fmt::print(b, names2, text) == text);
    })
