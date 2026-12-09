// Law NL-001 (KEEL-011): statement_breaks agrees with the independent model in
// tests/harness/nl_oracle.h on every token stream, including unbalanced and nonsensical ones. Every
// consumer (parser, fmt, LSP) calls statement_breaks, so they agree with each other too (NL-002).
#include "keel/lex.h"
#include "law.h"
#include "nl_oracle.h"

#include <vector>

namespace {

rc::Gen<std::vector<keel::lex::Token>> gen_stream() {
    const int kinds = static_cast<int>(keel::lex::Kind::Eof); // every kind but Eof
    // Delimiters are over-weighted so that deep and unbalanced nesting is common.
    const auto kind = rc::gen::weightedOneOf<int>(
        {{3, rc::gen::inRange(0, kinds)},
         {2, rc::gen::elementOf(std::vector<int>{static_cast<int>(keel::lex::Kind::LParen),
                                                 static_cast<int>(keel::lex::Kind::RParen),
                                                 static_cast<int>(keel::lex::Kind::LBracket),
                                                 static_cast<int>(keel::lex::Kind::RBracket),
                                                 static_cast<int>(keel::lex::Kind::LBrace),
                                                 static_cast<int>(keel::lex::Kind::RBrace)})}});
    const auto token = rc::gen::map(rc::gen::pair(kind, rc::gen::arbitrary<bool>()),
                                    [](const std::pair<int, bool>& p) {
                                        keel::lex::Token t;
                                        t.kind = static_cast<keel::lex::Kind>(p.first);
                                        t.nl_before = p.second;
                                        return t;
                                    });
    return rc::gen::map(rc::gen::container<std::vector<keel::lex::Token>>(token),
                        [](std::vector<keel::lex::Token> ts) {
                            keel::lex::Token eof;
                            eof.nl_before = true;
                            ts.push_back(eof);
                            return ts;
                        });
}

} // namespace

LAW("NL-001", "statement_breaks matches the independent model of keel-lexical(7) NEWLINES", [] {
    const auto tokens = *gen_stream();
    RC_ASSERT(keel::lex::statement_breaks(tokens) == nl_oracle::breaks(tokens));
})
