// Law PARSE-009 (KEEL-015): recovery is local. Take a well-formed program
// (tests/harness/ast_gen.h), make one single-token edit inside one item (delete the token, or
// replace it with a bracket, an operator, a keyword, a name or a string), and every other item
// parses to the same tree as before, in the same order. One mistake damages one item, never its
// neighbours.
#include "ast_equiv.h"
#include "ast_gen.h"
#include "keel/fmt.h"
#include "keel/parse.h"
#include "law.h"

#include <string>
#include <vector>

namespace {

struct Parsed {
    keel::SourceMap sm;
    keel::Interner names;
    keel::CollectingSink sink;
    keel::Arena arena;
    std::vector<keel::lex::Token> tokens;
    const keel::ast::Module* module = nullptr;
};

void parse_into(Parsed& p, const std::string& text) {
    const keel::FileId f = p.sm.add("loc.kl", text);
    p.tokens = keel::lex::lex(f, p.sm.text(f), p.names, p.sink);
    p.module = &keel::parse::parse(f, p.tokens, p.names, p.arena, p.sink);
}

// Is `needle` (all items but the edited one) a subsequence of `hay` (the items after the edit)?
bool subsequence(const std::vector<std::string>& needle, const std::vector<std::string>& hay) {
    std::size_t at = 0;
    for (const std::string& n : needle) {
        while (at < hay.size() && hay[at] != n) {
            ++at;
        }
        if (at == hay.size()) {
            return false;
        }
        ++at;
    }
    return true;
}

} // namespace

LAW("PARSE-009", "a one-token mistake in one item leaves every other item's tree unchanged", [] {
    const auto items =
        *rc::gen::suchThat(ast_gen::gen_module(), [](const auto& v) { return v.size() >= 2; });
    keel::Arena arena;
    keel::Interner names;
    const std::string text = keel::fmt::print(ast_gen::build(items, arena, names), names, "");
    Parsed before;
    parse_into(before, text);
    RC_ASSERT(before.sink.reported().empty());

    // Pick a token (not Eof) and the item that contains it.
    const std::size_t t = *rc::gen::inRange<std::size_t>(0, before.tokens.size() - 1);
    const keel::Span tok = before.tokens[t].span;
    std::size_t edited = 0;
    while (edited + 1 < before.module->items.size() &&
           before.module->items[edited + 1]->span.lo <= tok.lo) {
        ++edited;
    }
    const std::string replacement = *rc::gen::elementOf(std::vector<std::string>{
        "", "(", ")", "{", "}", "[", ",", "=", "+", "->", "let", "if", "x", "\"s\"", ";", ":"});
    const std::string broken =
        text.substr(0, tok.lo) + " " + replacement + " " + text.substr(tok.hi);
    RC_LOG() << "edit token " << t << " (item " << edited << ") to '" << replacement << "':\n"
             << broken;

    Parsed after;
    parse_into(after, broken);
    std::vector<std::string> others = ast_equiv::item_structures(*before.module, before.names);
    others.erase(others.begin() + static_cast<std::ptrdiff_t>(edited));
    RC_ASSERT(subsequence(others, ast_equiv::item_structures(*after.module, after.names)));
})
