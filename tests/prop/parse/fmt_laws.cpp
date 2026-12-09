// Laws of keel fmt (KEEL-100, keel-fmt(1) rules 16 to 18), on top of PARSE-001's printer:
// FMT-001: comments are kept, in order, with the program, and formatting is stable; a comment it
// has no place for is reported, never dropped in silence.
// FMT-002: breaking long lines keeps the program, is stable, and leaves no breakable line over
// 100 columns.
#include "ast_gen.h"
#include "keel/fmt.h"
#include "keel/lex.h"
#include "keel/parse.h"
#include "law.h"

#include <string>
#include <vector>

namespace {

struct Parsed {
    keel::SourceMap sources;
    keel::Interner names;
    keel::Arena arena;
    keel::CollectingSink sink;
    keel::FileId file;
    const keel::ast::Module* module = nullptr;
};

void parse_into(Parsed& p, const std::string& text) {
    p.file = p.sources.add("f.kl", text);
    const auto tokens = keel::lex::lex(p.file, p.sources.text(p.file), p.names, p.sink);
    p.module = &keel::parse::parse(p.file, tokens, p.names, p.arena, p.sink);
}

std::vector<std::string> comment_texts(const std::string& text) {
    std::vector<std::string> out;
    for (const keel::lex::Comment& c : keel::lex::comments(keel::FileId{}, text)) {
        out.push_back(text.substr(c.span.lo, c.span.len()));
    }
    return out;
}

std::vector<std::string> lines_of(const std::string& text) {
    std::vector<std::string> out;
    std::size_t at = 0;
    while (at < text.size()) {
        const std::size_t nl = text.find('\n', at);
        out.push_back(text.substr(at, nl - at));
        at = nl == std::string::npos ? text.size() : nl + 1;
    }
    return out;
}

} // namespace

LAW("FMT-001",
    "keel fmt keeps every comment it has a place for, in order, with the same program, and "
    "formatting again changes nothing; one it has no place for is reported",
    [] {
        const auto items = *ast_gen::gen_module();
        keel::Arena arena;
        keel::Interner names;
        const keel::ast::Module& a = ast_gen::build(items, arena, names);
        const std::vector<std::string> lines = lines_of(keel::fmt::print(a, names, ""));
        // Comments on their own lines before some lines, and at the end of some.
        std::string text;
        std::vector<std::string> inserted;
        std::vector<std::string> before_items; // above a top-level item: always has a place
        for (std::size_t i = 0; i < lines.size(); ++i) {
            const std::string& l = lines[i];
            const std::size_t indent = l.find_first_not_of(' ');
            if (indent != std::string::npos && *rc::gen::inRange(0, 4) == 0) {
                const std::string c = "// above " + std::to_string(i);
                text += std::string(indent, ' ') + c + "\n";
                inserted.push_back(c);
                const bool item = indent == 0 && l[0] != '}' && l[0] != ')' && l[0] != '=' &&
                                  l[0] != '/' && l[0] != '@';
                if (item && (i == 0 || lines[i - 1].empty())) {
                    before_items.push_back(c);
                }
            }
            text += l;
            if (indent != std::string::npos && *rc::gen::inRange(0, 4) == 0) {
                const std::string c = "// after " + std::to_string(i);
                text += " " + c;
                inserted.push_back(c);
            }
            text += "\n";
        }
        RC_LOG() << text;
        Parsed in;
        parse_into(in, text);
        RC_PRE(in.sink.error_count() == 0u); // a comment never makes a parse error, but be sure
        const keel::fmt::Formatted out =
            keel::fmt::format(*in.module, in.names, in.sources.text(in.file), in.file);
        RC_LOG() << "-- formatted:\n" << out.text;
        std::vector<std::string> misplaced;
        for (const keel::Span& sp : out.misplaced) {
            misplaced.push_back(text.substr(sp.lo, sp.len()));
        }
        RC_CLASSIFY(misplaced.empty(), "every comment kept");
        RC_CLASSIFY(!misplaced.empty(), "some comment had no place");
        RC_CLASSIFY(inserted.empty(), "no comment");
        for (const std::string& c : before_items) {
            RC_ASSERT(std::find(misplaced.begin(), misplaced.end(), c) == misplaced.end());
        }
        if (!misplaced.empty()) {
            for (const std::string& c : misplaced) { // each one is a comment of the input
                RC_ASSERT(std::find(inserted.begin(), inserted.end(), c) != inserted.end());
            }
            return;
        }
        RC_ASSERT(comment_texts(out.text) == inserted);
        Parsed again;
        parse_into(again, out.text);
        RC_ASSERT(again.sink.error_count() == 0u);
        RC_ASSERT(keel::fmt::structure(*again.module, again.names) ==
                  keel::fmt::structure(a, names));
        RC_ASSERT(keel::fmt::format(*again.module, again.names, again.sources.text(again.file),
                                    again.file)
                      .text == out.text);
    })

LAW("FMT-002",
    "breaking lines keeps the program, is stable, and leaves no line over 100 columns when each "
    "list element and chain operand fits",
    [] {
        // A fn with many parameters whose body is a chain of comparisons, and a call with many
        // arguments: long enough to need breaking, made of parts short enough to fit.
        const int params = *rc::gen::inRange(1, 12);
        const int terms = *rc::gen::inRange(1, 12);
        const int args = *rc::gen::inRange(1, 12);
        const auto name = [](const char* base, int i, int len) {
            return std::string(base) + std::to_string(i) +
                   std::string(static_cast<std::size_t>(len), 'x');
        };
        std::string sig = "fn f(";
        for (int i = 0; i < params; ++i) {
            sig += (i == 0 ? "" : ", ") + name("p", i, *rc::gen::inRange(0, 20)) + ": u64";
        }
        std::string body;
        for (int i = 0; i < terms; ++i) {
            const char* op = *rc::gen::element("&&", "||");
            body += (i == 0 ? "" : std::string(" ") + op + " ") +
                    name("a", i, *rc::gen::inRange(0, 16)) + " < " +
                    std::to_string(*rc::gen::inRange(0, 100000));
        }
        std::string call = "    let v = g(";
        for (int i = 0; i < args; ++i) {
            call += (i == 0 ? "" : ", ") + name("b", i, *rc::gen::inRange(0, 20));
        }
        const std::string text =
            sig + ") -> bool = " + body + "\n\nfn main() {\n" + call + ")\n}\n";
        RC_LOG() << text;
        Parsed in;
        parse_into(in, text);
        RC_ASSERT(in.sink.error_count() == 0u);
        const keel::fmt::Formatted out =
            keel::fmt::format(*in.module, in.names, in.sources.text(in.file), in.file);
        RC_LOG() << "-- formatted:\n" << out.text;
        RC_ASSERT(out.misplaced.empty());
        for (const std::string& l : lines_of(out.text)) {
            RC_ASSERT(l.size() <= 100u);
        }
        Parsed again;
        parse_into(again, out.text);
        RC_ASSERT(again.sink.error_count() == 0u);
        RC_ASSERT(keel::fmt::structure(*again.module, again.names) ==
                  keel::fmt::structure(*in.module, in.names));
        RC_ASSERT(keel::fmt::format(*again.module, again.names, again.sources.text(again.file),
                                    again.file)
                      .text == out.text);
    })
