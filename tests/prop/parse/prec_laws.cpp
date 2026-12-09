// Law PARSE-008: for every expression built from the precedence table's operators, the parser's
// grouping (ast::parenthesize) equals the grouping of an independent shunting-yard model of
// keel-syntax(7) PRECEDENCE (tests/harness/prec_oracle.h), and P0005 is reported exactly when due.
#include "keel/parse.h"
#include "law.h"
#include "prec_oracle.h"

#include <string>
#include <vector>

namespace {

// Up to `max` elements. Precedence interactions are local, so short lists find every grouping
// bug; unbounded RapidCheck containers made each case ~30k tokens and 13 ms.
template <class G> auto up_to(int max, G gen) {
    return rc::gen::mapcat(rc::gen::inRange(0, max + 1), [gen](int n) {
        return rc::gen::container<std::vector<std::string>>(static_cast<std::size_t>(n), gen);
    });
}

// operand = { prefix } name { postfix } { as type }, rendered with spaces between all tokens.
rc::Gen<std::string> gen_operand() {
    using V = std::vector<std::string>;
    return rc::gen::map(rc::gen::tuple(up_to(3, rc::gen::elementOf(V{"-", "!", "*", "&", "&mut"})),
                                       rc::gen::elementOf(V{"a", "b", "c", "x"}),
                                       up_to(3, rc::gen::elementOf(V{"?", "[ i ]", ". f", "( )"})),
                                       up_to(2, rc::gen::elementOf(V{"as u8", "as u64"}))),
                        [](const std::tuple<V, std::string, V, V>& t) {
                            std::string s;
                            for (const auto& p : std::get<0>(t)) {
                                s += p + " ";
                            }
                            s += std::get<1>(t);
                            for (const auto& p : std::get<2>(t)) {
                                s += " " + p;
                            }
                            for (const auto& p : std::get<3>(t)) {
                                s += " " + p;
                            }
                            return s;
                        });
}

rc::Gen<std::string> gen_expr() {
    std::vector<std::string> ops;
    for (const auto& [op, info] : prec_oracle::binary_ops()) {
        ops.push_back(op);
    }
    using Tail = std::vector<std::pair<std::string, std::string>>;
    const auto step = rc::gen::pair(rc::gen::elementOf(ops), gen_operand());
    const auto tail = rc::gen::mapcat(rc::gen::inRange(0, 13), [step](int n) { // up to 12 operators
        return rc::gen::container<Tail>(static_cast<std::size_t>(n), step);
    });
    return rc::gen::map(rc::gen::pair(gen_operand(), tail),
                        [](const std::pair<std::string, Tail>& p) {
                            std::string s = p.first;
                            for (const auto& [op, rhs] : p.second) {
                                s.append(" ").append(op).append(" ").append(rhs);
                            }
                            return s;
                        });
}

} // namespace

LAW("PARSE-008", "the parser groups every expression exactly as keel-syntax(7) PRECEDENCE says",
    [] {
        const std::string text = *gen_expr();
        const prec_oracle::Result want = prec_oracle::expect(text);
        keel::SourceMap sm;
        const keel::FileId f = sm.add("p.kl", "fn e() = " + text);
        keel::Interner names;
        keel::CollectingSink sink;
        keel::Arena arena;
        const auto tokens = keel::lex::lex(f, sm.text(f), names, sink);
        const keel::ast::Module& m = keel::parse::parse(f, tokens, names, arena, sink);
        bool p0005 = false;
        for (const auto& d : sink.reported()) {
            RC_ASSERT(d.code == keel::Code::P0005); // nothing else may go wrong on these inputs
            p0005 = true;
        }
        RC_ASSERT(p0005 == want.p0005);
        const auto& fn = keel::ast::as<keel::ast::FnItem>(*m.items[0]);
        RC_ASSERT(keel::ast::parenthesize(*fn.body, names) == want.grouping);
    })
