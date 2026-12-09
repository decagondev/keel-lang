// PARSE-003 (totality: no crash, no hang, no sanitizer report) plus PARSE-002 and PARSE-004 on
// arbitrary bytes, lexed and parsed, checked by tests/harness/parse_oracle.h. When an input parses
// without errors, PARSE-001 on real text too: print it, parse that, and the trees are equivalent
// and printing is stable (docs/architecture/12-tooling.md: parse(fmt(x)) ≅ parse(x)).
#include "ast_equiv.h"
#include "keel/fmt.h"
#include "keel/parse.h"
#include "parse_oracle.h"

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <string>

// NOLINTNEXTLINE(readability-identifier-naming): name fixed by the libFuzzer ABI
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    const std::string src(data, data + size);
    keel::SourceMap sm;
    const keel::FileId f = sm.add("fuzz.kl", src);
    keel::Interner names;
    keel::CollectingSink sink;
    keel::Arena arena;
    const auto tokens = keel::lex::lex(f, sm.text(f), names, sink);
    const keel::ast::Module& m = keel::parse::parse(f, tokens, names, arena, sink);
    if (const std::string problem = parse_oracle::check(m, names, src.size(), sink.error_count());
        !problem.empty()) {
        std::cerr << problem << '\n';
        std::abort();
    }
    if (sink.error_count() != 0) {
        return 0;
    }
    const std::string printed = keel::fmt::print(m, names, src);
    keel::SourceMap sm2;
    const keel::FileId f2 = sm2.add("printed.kl", printed);
    keel::Interner names2;
    keel::CollectingSink sink2;
    keel::Arena arena2;
    const auto tokens2 = keel::lex::lex(f2, sm2.text(f2), names2, sink2);
    const keel::ast::Module& m2 = keel::parse::parse(f2, tokens2, names2, arena2, sink2);
    if (sink2.error_count() != 0 ||
        ast_equiv::structure(m2, names2) != ast_equiv::structure(m, names) ||
        keel::fmt::print(m2, names2, printed) != printed) {
        std::cerr << "PARSE-001: printing changed the program or is not stable:\n"
                  << printed << '\n';
        std::abort();
    }
    return 0;
}
