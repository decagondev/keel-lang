// keel/parse.h: the public interface of keel_parse, and the only header other libraries may
// include. Responsibility: Parser: tokens to AST (recursive descent + Pratt), with error recovery.
// Design: docs/architecture/03-parser-and-ast.md · Grammar: manual/keel-syntax.7.md
// Implemented by: KEEL-012..015
#pragma once

#include "keel/ast.h"
#include "keel/diag.h"
#include "keel/lex.h"
#include "keel/support.h"

#include <span>

namespace keel::parse {

// Parses one file's tokens (from keel::lex::lex, ending with Eof). Always returns a whole Module:
// a syntax error is reported to `diags` and leaves an Error node, so later stages can skip just the
// broken item (laws PARSE-002..003). Every node is allocated in `arena`.
[[nodiscard]] const ast::Module& parse(FileId file, std::span<const lex::Token> tokens,
                                       const Interner& names, Arena& arena, DiagSink& diags);

} // namespace keel::parse
