// Laws PARSE-002 (span nesting), PARSE-003 (totality) and PARSE-004 (no silent errors), checked by
// tests/harness/parse_oracle.h on random Keel-shaped input. Fragments are biased toward real syntax
// so the generator reaches deep into the parser instead of failing at the first token.
#include "keel/parse.h"
#include "law.h"
#include "parse_oracle.h"

#include <string>
#include <vector>

namespace {

rc::Gen<std::string> gen_soup() {
    static const std::vector<std::string> pieces = {
        "fn ",     "f",      "x",         "(",        ")",          "{",          "}",
        "[",       "]",      "=",         " = ",      "+",          " - ",        "*",
        "<",       "<=",     "==",        "==>",      "<==>",       "..",         "&&",
        ",",       ":",      ": u32",     "->",       " -> u32",    ".",          "\n",
        "\n",      "\n",     " ",         ";",        "1",          "0x1F",       "\"s\"",
        "true",    "result", "requires ", "ensures ", "decreases ", "invariant ", "let ",
        "var ",    "return", "assert ",   "if ",      " else ",     "use ",       "pub ",
        "/// d\n", "_",      "+=",        "$",        "b'a'",       "\"open",     "-",
        "!",       "&",      "&mut ",     " as ",     " as u8",     "?",          "[",
        "]",       "*",      "x[1]",      "a[i..j]",  "f(x)?",      "-x as u8"}; // KEEL-013
    return rc::gen::map(rc::gen::container<std::vector<std::string>>(rc::gen::elementOf(pieces)),
                        [](const std::vector<std::string>& ps) {
                            std::string s;
                            for (const auto& p : ps) {
                                s += p;
                            }
                            return s;
                        });
}

// Soup alone rarely gets past an item header, so most cases are wrapped in a function's expression
// body or block: that is where expressions, statements and their spans are exercised.
rc::Gen<std::string> gen_source() {
    return rc::gen::oneOf(
        gen_soup(), rc::gen::map(gen_soup(), [](const std::string& s) { return "fn f() = " + s; }),
        rc::gen::map(gen_soup(), [](const std::string& s) { return "fn f() {\n" + s + "\n}"; }));
}

std::string parse_and_check(const std::string& src) {
    keel::SourceMap sm;
    const keel::FileId f = sm.add("p.kl", src);
    keel::Interner names;
    keel::CollectingSink sink;
    keel::Arena arena;
    const auto tokens = keel::lex::lex(f, sm.text(f), names, sink);
    const keel::ast::Module& m =
        keel::parse::parse(f, tokens, names, arena, sink); // PARSE-003: returns
    return parse_oracle::check(m, names, src.size(), sink.error_count());
}

} // namespace

LAW("PARSE-002", "every node's span lies inside its parent's, after its previous sibling", [] {
    const std::string problem = parse_and_check(*gen_source());
    RC_ASSERT(!problem.starts_with("PARSE-002"));
})

LAW("PARSE-003", "parse terminates on every token stream, Keel-shaped or arbitrary", [] {
    const std::string src = *rc::gen::oneOf(gen_source(), rc::gen::arbitrary<std::string>());
    (void)parse_and_check(src); // reaching here is the law; ctest's timeout catches a hang
    RC_SUCCEED("parsed");
})

LAW("PARSE-004", "a tree with an error node always comes with an error diagnostic", [] {
    const std::string problem = parse_and_check(*gen_source());
    RC_ASSERT(!problem.starts_with("PARSE-004"));
})
