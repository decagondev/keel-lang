// Includes its own public header first, which proves the header is self-contained.
#include "keel/parse.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Recursive descent for items and statements; precedence climbing over one table for binary
// operators (docs/architecture/03-parser-and-ast.md). Every rule is in keel-syntax(7); when they
// disagree, the manual wins.
//
// Two invariants keep the parser total (PARSE-003): every loop either consumes a token or exits,
// and a rule that fails returns an Error node instead of throwing or looping.

namespace keel::parse {
namespace {

using ast::BinOp;
using lex::Kind;

// ---- The binary-operator table (keel-syntax(7) PRECEDENCE). Adding an operator is one line.

// Which token spells which operator. Level and associativity come from ast::op_info, the one copy
// of keel-syntax(7) PRECEDENCE shared with the printer (KEEL-014).
using ast::Assoc;
struct BinaryToken {
    Kind token;
    BinOp op;
};
constexpr std::array kBinaryOps{
    BinaryToken{Kind::Iff, BinOp::Iff},
    BinaryToken{Kind::Implies, BinOp::Implies},
    BinaryToken{Kind::OrOr, BinOp::Or},
    BinaryToken{Kind::AndAnd, BinOp::And},
    BinaryToken{Kind::EqEq, BinOp::Eq},
    BinaryToken{Kind::NotEq, BinOp::Ne},
    BinaryToken{Kind::Lt, BinOp::Lt},
    BinaryToken{Kind::LtEq, BinOp::Le},
    BinaryToken{Kind::Gt, BinOp::Gt},
    BinaryToken{Kind::GtEq, BinOp::Ge},
    BinaryToken{Kind::Pipe, BinOp::BitOr},
    BinaryToken{Kind::Caret, BinOp::BitXor},
    BinaryToken{Kind::Amp, BinOp::BitAnd},
    BinaryToken{Kind::Shl, BinOp::Shl},
    BinaryToken{Kind::Shr, BinOp::Shr},
    BinaryToken{Kind::DotDot, BinOp::Range},
    BinaryToken{Kind::DotDotEq, BinOp::RangeIncl},
    BinaryToken{Kind::Plus, BinOp::Add},
    BinaryToken{Kind::Minus, BinOp::Sub},
    BinaryToken{Kind::PlusWrap, BinOp::AddWrap},
    BinaryToken{Kind::MinusWrap, BinOp::SubWrap},
    BinaryToken{Kind::Star, BinOp::Mul},
    BinaryToken{Kind::Slash, BinOp::Div},
    BinaryToken{Kind::Percent, BinOp::Rem},
    BinaryToken{Kind::StarWrap, BinOp::MulWrap},
};
constexpr int kLowestLevel = 1;
// Nesting limit (P0006). Recursive descent recurses once per level; without a limit a file of
// 100 000 `(` would overflow the stack, breaking totality (PARSE-003). Recursion in this file is
// bounded by it, hence the NOLINT(misc-no-recursion) below.
constexpr int kMaxDepth = 256;

// The operator a token spells, with its precedence; nullopt if it is not a binary operator.
struct BinaryOp {
    BinOp op;
    int level;
    Assoc assoc;
};
std::optional<BinaryOp> binary_op(Kind kind) {
    const auto* it = std::find_if(kBinaryOps.begin(), kBinaryOps.end(),
                                  [&](const BinaryToken& b) { return b.token == kind; });
    if (it == kBinaryOps.end()) {
        return std::nullopt;
    }
    const ast::OpInfo info = ast::op_info(it->op);
    return BinaryOp{it->op, info.level, info.assoc};
}

std::optional<ast::AssignOp> assign_op(Kind kind) {
    constexpr std::array<std::pair<Kind, ast::AssignOp>, 11> kOps{{
        {Kind::Eq, ast::AssignOp::Set},
        {Kind::PlusEq, ast::AssignOp::Add},
        {Kind::MinusEq, ast::AssignOp::Sub},
        {Kind::StarEq, ast::AssignOp::Mul},
        {Kind::SlashEq, ast::AssignOp::Div},
        {Kind::PercentEq, ast::AssignOp::Rem},
        {Kind::AmpEq, ast::AssignOp::BitAnd},
        {Kind::PipeEq, ast::AssignOp::BitOr},
        {Kind::CaretEq, ast::AssignOp::BitXor},
        {Kind::ShlEq, ast::AssignOp::Shl},
        {Kind::ShrEq, ast::AssignOp::Shr},
    }};
    for (const auto& [k, op] : kOps) {
        if (k == kind) {
            return op;
        }
    }
    return std::nullopt;
}

bool is_contract_keyword(Kind k) {
    return k == Kind::KwRequires || k == Kind::KwEnsures || k == Kind::KwDecreases;
}

// Keywords that start an item, for resynchronizing after an error at item level.
bool starts_item(Kind k) {
    return k == Kind::KwFn || k == Kind::KwPub || k == Kind::KwUse || k == Kind::KwSpec ||
           k == Kind::KwLemma || k == Kind::KwTrusted || k == Kind::KwStruct || k == Kind::KwEnum ||
           k == Kind::KwType || k == Kind::KwTrait || k == Kind::KwImpl || k == Kind::KwLaw ||
           k == Kind::KwConst || k == Kind::KwExtern || k == Kind::KwTest || k == Kind::Doc;
}

std::string quoted(std::string_view s) {
    return "`" + std::string(s) + "`";
}

// One edit apart: a letter inserted, deleted, replaced, or two neighbours swapped. Used for
// "did you mean `requires`?" on misspelled keywords (KEEL-015).
bool one_edit_apart(std::string_view a, std::string_view b) {
    if (a == b || a.size() < 2) {
        return false;
    }
    if (a.size() == b.size()) {
        std::size_t first = 0;
        while (a[first] == b[first]) {
            ++first;
        }
        const bool replaced = a.substr(first + 1) == b.substr(first + 1);
        const bool swapped = first + 1 < a.size() && a[first] == b[first + 1] &&
                             a[first + 1] == b[first] && a.substr(first + 2) == b.substr(first + 2);
        return replaced || swapped;
    }
    const std::string_view longer = a.size() > b.size() ? a : b;
    const std::string_view shorter = a.size() > b.size() ? b : a;
    if (longer.size() != shorter.size() + 1) {
        return false;
    }
    for (std::size_t i = 0; i < longer.size(); ++i) {
        if (std::string(longer.substr(0, i)) + std::string(longer.substr(i + 1)) == shorter) {
            return true;
        }
    }
    return false;
}

// The keyword in `candidates` that `word` misspells, if any.
std::optional<std::string_view> misspelled(std::string_view word,
                                           std::initializer_list<std::string_view> candidates) {
    for (const std::string_view c : candidates) {
        if (one_edit_apart(word, c)) {
            return c;
        }
    }
    return std::nullopt;
}

// "`a`", "`a` or `b`", "`a`, `b` or `c`"
std::string one_of(std::initializer_list<std::string_view> options) {
    std::string out;
    std::size_t i = 0;
    for (const std::string_view o : options) {
        if (i > 0) {
            out += i + 1 == options.size() ? " or " : ", ";
        }
        out += o;
        ++i;
    }
    return out;
}

template <class T> std::span<const T> to_span(Arena& arena, const std::vector<T>& items) {
    const std::span<T> out = arena.make_array<T>(items.size());
    std::copy(items.begin(), items.end(), out.begin());
    return out;
}

// NOLINTBEGIN(misc-no-recursion): recursive descent, bounded by kMaxDepth
class Parser {
  public:
    Parser(FileId file, std::span<const lex::Token> tokens, const Interner& names, Arena& arena,
           DiagSink& diags)
        : file_(file), tokens_(tokens), breaks_(lex::statement_breaks(tokens)), names_(&names),
          arena_(&arena), diags_(&diags) {
        KEEL_ASSERT(!tokens.empty() && tokens.back().kind == Kind::Eof,
                    "token stream must end with Eof");
    }

    const ast::Module& module() {
        std::vector<const ast::Item*> items;
        while (!at(Kind::Eof)) {
            // The `}` of an impl that an unindented item already ended (see impl_item): the
            // mistake has its message, so the brace gets none.
            if (owed_impl_close_ && at(Kind::RBrace) && lex::in_first_column(peek())) {
                owed_impl_close_ = false;
                bump();
                continue;
            }
            const std::size_t before = pos_;
            if (const ast::Item* item = this->item()) {
                items.push_back(item);
            }
            // Every path through item() consumes a token, so this cannot fire. In assertion builds
            // (dev, fuzz, the laws) a regression aborts loudly; in release it still terminates.
            KEEL_ASSERT(pos_ != before, "item() made no progress (PARSE-003)");
            if (pos_ == before) {
                bump();
            }
        }
        auto* m = arena_->make<ast::Module>();
        m->file = file_;
        m->span = Span{file_, 0, tokens_.back().span.hi};
        m->items = to_span(*arena_, items);
        return *m;
    }

  private:
    // ---- Token access

    [[nodiscard]] const lex::Token& peek(std::size_t ahead = 0) const {
        if (ahead == 0 && rest_) {
            return *rest_;
        }
        return tokens_[std::min(pos_ + ahead, tokens_.size() - 1)];
    }
    [[nodiscard]] Kind kind() const { return peek().kind; }
    [[nodiscard]] bool at(Kind k) const { return kind() == k; }
    // A statement-ending newline comes before the current token (keel-lexical(7) NEWLINES).
    [[nodiscard]] bool at_break() const {
        return !rest_ && breaks_[std::min(pos_, breaks_.size() - 1)]; // no break inside a token
    }
    // The current token continues the current statement: no break, not end of file.
    [[nodiscard]] bool on_line() const { return !at_break() && !at(Kind::Eof); }
    lex::Token bump() { // a copy: the rest of a split token (`close_angle`) lives in `rest_`
        const lex::Token t = peek();
        rest_.reset(); // the rest of a split token is the whole of it that is left
        if (pos_ < tokens_.size() - 1) {
            ++pos_;
        }
        return t;
    }
    bool eat(Kind k) {
        if (at(k)) {
            bump();
            return true;
        }
        return false;
    }
    [[nodiscard]] std::uint32_t start() const { return peek().span.lo; }
    // End of the last consumed token: where a node that ends here ends.
    [[nodiscard]] std::uint32_t prev_end() const {
        if (rest_) {
            return rest_->span.lo; // the split-off `>` ends where the rest begins
        }
        return pos_ == 0 ? peek().span.lo : tokens_[pos_ - 1].span.hi;
    }
    // The span of a node that started at `lo`. A node that consumed no tokens (it holds only an
    // error) is empty at the end of the last token, the same place as its error child, so spans
    // still nest (PARSE-002).
    [[nodiscard]] Span from(std::uint32_t lo) const {
        return prev_end() > lo ? Span{file_, lo, prev_end()} : here_empty();
    }
    [[nodiscard]] Span here_empty() const { return Span{file_, prev_end(), prev_end()}; }
    // The span of any node whose first child is an expression (operators, calls, fields, assignment
    // and expression statements): from that child, which may be an empty error node before the
    // current token, to the last token consumed (PARSE-002).
    [[nodiscard]] Span from_operand(const ast::Expr& first) const {
        return Span{file_, first.span.lo, std::max(first.span.hi, prev_end())};
    }

    // A break before the current token means "the line ended" only when the current statement or
    // item had already begun; the first token of a statement always follows a break.
    [[nodiscard]] bool line_ended() const { return at_break() && pos_ != line_start_; }

    // What the user sees as "found ...".
    [[nodiscard]] std::string found() const {
        if (at(Kind::Eof)) {
            return "end of file";
        }
        if (line_ended()) {
            return "end of line";
        }
        const lex::Token& t = peek();
        return t.text.valid() ? quoted(names_->str(t.text)) : quoted(lex::spelling(t.kind));
    }

    // ---- Diagnostics: one mistake, one message (KEEL-015, keel-errors(7)).
    //
    // At most one per token position, and none while `quiet_`: after an error (or a token the lexer
    // already complained about) the rest of the statement is assumed to be fallout. A new statement
    // or item starts loud again.

    void report(Code code, std::string message, std::optional<Span> where = std::nullopt,
                std::string help = {}) {
        if (quiet_ || last_error_pos_ == pos_) {
            return;
        }
        last_error_pos_ = pos_;
        quiet_ = true;
        // At a line break, point just after the last token: that is where something is missing.
        const Span at_token =
            line_ended() || at(Kind::Eof) ? Span{file_, prev_end(), prev_end()} : peek().span;
        Diagnostic d(code, where.value_or(at_token), std::move(message));
        if (!help.empty()) {
            d.with_help(std::move(help));
        }
        diags_->report(std::move(d));
    }
    // The current token is the first of an item at the start of a line: every open construct ends
    // here (keel-lexical(7) "Items always start fresh"; never true for the item's own first token).
    [[nodiscard]] bool at_item_line() const {
        return pos_ != line_start_ && lex::starts_item_line(peek());
    }
    void expected(std::initializer_list<std::string_view> options) {
        report(Code::P0002, "expected " + one_of(options) + ", found " + found());
    }
    bool expect(Kind k) {
        if (on_line() && eat(k)) {
            return true;
        }
        expected({quoted(lex::spelling(k))});
        return false;
    }

    // Skips to the end of the current statement: the next break or `}` at this nesting depth. At
    // the statement's first token it skips that token first, so recovery always makes progress.
    void sync_statement() {
        if (pos_ == line_start_ && !at(Kind::RBrace)) {
            bump();
        }
        int depth = 0;
        while (!at(Kind::Eof) && !at_item_line()) {
            if (depth == 0 && (at_break() || at(Kind::RBrace) || at(Kind::Semi))) {
                return;
            }
            const Kind k = bump().kind;
            depth += (k == Kind::LParen || k == Kind::LBracket || k == Kind::LBrace) ? 1 : 0;
            depth -= (k == Kind::RParen || k == Kind::RBracket || k == Kind::RBrace) ? 1 : 0;
            if (depth < 0) {
                return;
            }
        }
    }
    // Skips to the next token that can start an item at the start of a line.
    void sync_item() {
        if (pos_ == line_start_ || !at_item_line()) {
            bump(); // skip at least the item's first token, so a broken item is never retried
        }
        // Inside an impl this may skip its `}` too: the next top-level item, in the first column,
        // then ends the impl (impl_item), so the trees are the same either way.
        while (!at(Kind::Eof) && !at_item_line() && !(at_break() && starts_item(kind()))) {
            bump();
        }
    }

    // ---- Nesting depth (P0006)

    // Counts one level of nesting for its lifetime.
    class Nest {
      public:
        explicit Nest(int& depth) : depth_(&depth) { ++*depth_; }
        Nest(const Nest&) = delete;
        Nest& operator=(const Nest&) = delete;
        Nest(Nest&&) = delete;
        Nest& operator=(Nest&&) = delete;
        ~Nest() { --*depth_; }

      private:
        int* depth_;
    };

    // At the limit: report once, then skip the rest of the over-deep region (to the closer that
    // ends it), so each enclosing level finds its own closer and unwinds without more errors.
    [[nodiscard]] bool too_deep() {
        if (depth_ < kMaxDepth) {
            return false;
        }
        if (!reported_depth_) {
            reported_depth_ = true;
            Diagnostic d(Code::P0006, peek().span,
                         "nested more than " + std::to_string(kMaxDepth) + " levels deep");
            d.with_help("split the expression with `let`, or move inner blocks into functions");
            diags_->report(std::move(d));
        }
        int open = 0;
        while (!at(Kind::Eof)) {
            const Kind k = kind();
            if (k == Kind::LParen || k == Kind::LBracket || k == Kind::LBrace) {
                ++open;
            } else if (k == Kind::RParen || k == Kind::RBracket || k == Kind::RBrace) {
                if (open == 0) {
                    break;
                }
                --open;
            }
            bump();
        }
        return true;
    }

    // ---- Struct literals (W3): where `Path {` would be confused with a block, they are off.

    // Sets no_struct_ for its lifetime: `if`/`while`/`match` heads, `for` ranges, contracts, loop
    // clauses, struct invariants and `where` clauses (P0003). Brackets and blocks turn it back off.
    class StructLits {
      public:
        StructLits(bool& flag, bool forbidden) : flag_(&flag), saved_(flag) { flag = forbidden; }
        StructLits(const StructLits&) = delete;
        StructLits& operator=(const StructLits&) = delete;
        StructLits(StructLits&&) = delete;
        StructLits& operator=(StructLits&&) = delete;
        ~StructLits() { *flag_ = saved_; }

      private:
        bool* flag_;
        bool saved_;
    };
    const ast::Expr* head_expr() { // an expression followed by a block or by more clauses
        const StructLits no(no_struct_, true);
        return expr();
    }
    const ast::Expr* open_expr() { // inside brackets or a block: struct literals are fine again
        const StructLits yes(no_struct_, false);
        return expr();
    }

    // ---- Node construction

    template <class T> T* node(auto kind, Span span) {
        T* n = arena_->make<T>();
        n->kind = kind;
        n->span = span;
        return n;
    }
    const ast::Expr* error_expr() { return node<ast::Expr>(ast::ExprKind::Error, here_empty()); }
    ast::Ident ident() {
        const lex::Token t = bump();
        return ast::Ident{t.text, t.span};
    }

    // ---- Items

    const ast::Item* item() {
        const std::uint32_t doc_lo = start();
        bool has_doc = false;
        while (at(Kind::Doc)) {
            bump();
            has_doc = true;
        }
        const Span doc = has_doc ? from(doc_lo) : Span{file_, doc_lo, doc_lo};
        if (at(Kind::Eof)) {
            return nullptr; // trailing doc comment
        }
        if (is_contract_keyword(kind())) {
            report(Code::P0004,
                   quoted(lex::spelling(kind())) +
                       " after the body: contracts go between the signature and the body");
            bump();
            (void)expr();
            return nullptr;
        }
        line_start_ = pos_;
        quiet_ = false;
        const std::span<const ast::Attr> attributes = attrs();
        const std::uint32_t lo = start();
        const bool is_pub = eat(Kind::KwPub);
        const bool is_trusted = eat(Kind::KwTrusted); // keel-trusted(7)
        ast::Item* result = nullptr;
        if (is_trusted && !at(Kind::KwFn) && !at(Kind::KwSpec) && !at(Kind::KwStruct)) {
            expected({"`fn`", "`spec`", "`struct`"});
            sync_item();
            result = node<ast::Item>(ast::ItemKind::Error, from(lo));
        } else if (at(Kind::KwFn) || at(Kind::KwLemma) || at(Kind::KwSpec)) {
            trusted_ = is_trusted;
            result = fn();
            trusted_ = false;
        } else if (at(Kind::KwConst)) {
            result = const_item();
        } else if (at(Kind::KwExtern) && !is_trusted) {
            result = extern_fn();
        } else if (ast::Item* w3 = w3_item(is_pub)) {
            result = w3;
        } else if (at(Kind::KwUse) && !is_pub) {
            result = use();
        } else {
            result = not_an_item(lo, is_pub);
        }
        result->span = from(lo);
        result->is_pub = is_pub;
        result->is_trusted = is_trusted;
        result->doc = doc;
        result->attrs = attributes;
        const bool resume_here =
            (last_error_pos_ == pos_ && starts_item(kind())) || // already reported
            (impl_depth_ > 0 && at(Kind::RBrace));              // impl X { fn f() = 1 }
        if (on_line() && !eat(Kind::Semi) && !is_contract_keyword(kind()) && !resume_here) {
            expected({"a new line after the item"}); // contracts after the body get P0004 next
            sync_item();
        }
        return result;
    }

    // struct, enum, type, impl or test (W3); null if none starts here. impl and test are never pub.
    ast::Item* w3_item(bool is_pub) {
        if (at(Kind::KwStruct)) {
            return struct_item();
        }
        if (at(Kind::KwLaw)) {
            return law_item();
        }
        if (at(Kind::KwEnum)) {
            return enum_item();
        }
        if (at(Kind::KwType)) {
            return alias_item();
        }
        if (at(Kind::KwTrait)) {
            return trait_item();
        }
        if (is_pub) {
            return nullptr;
        }
        if (at(Kind::KwImpl)) {
            return impl_item();
        }
        return at(Kind::KwTest) ? test_item() : nullptr;
    }

    // trait ident [ generics ] "{" { fn_sig | law } "}"  (W4, KEEL-028). Its items are indented, as
    // an impl's are.
    ast::Item* trait_item() {
        bump(); // trait
        const auto name = item_name("a trait name");
        if (!name) {
            return node<ast::Item>(ast::ItemKind::Error, {});
        }
        auto* tr = node<ast::TraitItem>(ast::ItemKind::Trait, {});
        tr->name = *name;
        tr->type_params = generics().params;
        std::vector<const ast::Item*> items;
        if (expect(Kind::LBrace)) {
            if (too_deep()) { // as in impl_item (BUG-0071)
                eat(Kind::RBrace);
                return tr;
            }
            const Nest nest(depth_);
            ++trait_depth_;
            while (!at(Kind::RBrace) && !at(Kind::Eof)) {
                if (at_item_line() && lex::in_first_column(peek())) {
                    report(
                        Code::P0002,
                        "expected `}` to close the trait, found `" +
                            std::string(lex::spelling(kind())) + "`",
                        peek().span,
                        "indent the trait's items, or close the trait with `}` before this item");
                    --trait_depth_;
                    tr->items = to_span(*arena_, items);
                    return tr;
                }
                const std::size_t before = pos_;
                if (const ast::Item* inner = item()) {
                    items.push_back(inner);
                }
                if (pos_ == before) {
                    bump();
                }
            }
            --trait_depth_;
            line_start_ = pos_;
            close_list(Kind::RBrace, {"`}`"});
        }
        tr->items = to_span(*arena_, items);
        return tr;
    }

    // law ident "(" params ")" ":" expr [ "by" block ]  (W3)
    ast::Item* law_item() {
        bump(); // law
        const auto name = item_name("a law name");
        if (!name) {
            return node<ast::Item>(ast::ItemKind::Error, {});
        }
        auto* law = node<ast::LawItem>(ast::ItemKind::Law, {});
        law->name = *name;
        law->params = params();
        law->rule = expect(Kind::Colon) ? expr() : error_expr();
        if (eat(Kind::KwBy)) { // `by` may start the next line (keel-lexical(7))
            law->proof = block();
        }
        return law;
    }

    // A name after `struct`, `enum`, `type` or `fn`: on the same line, an identifier.
    std::optional<ast::Ident> item_name(std::string_view what) {
        if (!on_line() || !at(Kind::Ident)) {
            expected({what});
            sync_item();
            return std::nullopt;
        }
        return ident();
    }

    // The elements of a braced list (struct fields, enum variants, struct literal fields), then its
    // `}`: `element(lo)` parses one that starts with an identifier (or with `pub` and one, if
    // pub_fields: a line starting `pub` is otherwise an item line). Anything else is reported and
    // skipped to the next separator.
    template <class Element>
    void braced_elements(std::initializer_list<std::string_view> what, bool pub_fields,
                         Element element) {
        const auto at_pub_field = [&] {
            return pub_fields && at(Kind::KwPub) && peek(1).kind == Kind::Ident;
        };
        while (!at(Kind::RBrace) && !at(Kind::Eof) && (!at_item_line() || at_pub_field())) {
            const std::size_t progress_from = pos_;
            if (at(Kind::Ident) || at_pub_field()) {
                element(start());
            } else {
                expected(what);
                if (!skip_element(progress_from)) {
                    break; // a closer that is not ours: the enclosing list handles it
                }
            }
            if (!list_separator()) {
                break;
            }
            KEEL_ASSERT(pos_ != progress_from, "a list element made no progress (PARSE-003)");
        }
        close_list(Kind::RBrace, {"`}`"});
    }

    // Skips a broken element of a braced list; false if that consumed nothing.
    bool skip_element(std::size_t from) {
        skip_in_list(Kind::RBrace);
        return pos_ != from;
    }

    // SEP between the elements of a declaration list in braces: `,` or a new line (keel-syntax(7)).
    // False (after reporting) when neither is there.
    bool list_separator() {
        if (eat(Kind::Comma)) {
            quiet_ = false; // a `,` resynchronizes
            return true;
        }
        // A line break always separates two elements, even after `>` closing type arguments, which
        // the newline rule reads as an operator ending the line (`x: Option<u8>` then `y: u8`).
        if (at(Kind::RBrace) || at_break() || lex::begins_line(peek())) {
            quiet_ = false;
            return true;
        }
        expected({"`,`", "a new line", "`}`"});
        skip_in_list(Kind::RBrace);
        return eat(Kind::Comma) || at_break();
    }

    // struct ident [ generics ] "{" [ field { SEP field } ] "}" [ "invariant" expr ]  (W3)
    ast::Item* struct_item() {
        bump(); // struct
        const auto name = item_name("a struct name");
        if (!name) {
            return node<ast::Item>(ast::ItemKind::Error, {});
        }
        auto* st = node<ast::StructItem>(ast::ItemKind::Struct, {});
        st->name = *name;
        const Generics g = generics();
        st->type_params = g.params;
        st->const_params = g.consts;
        st->bounds = g.bounds;
        std::vector<ast::Field> fields;
        if (expect(Kind::LBrace)) {
            braced_elements({"a field name", "`}`"}, true, [&](std::uint32_t lo) {
                ast::Field f;
                f.is_pub = eat(Kind::KwPub);
                f.name = ident();
                f.type = expect(Kind::Colon) ? type()
                                             : node<ast::Type>(ast::TypeKind::Error, here_empty());
                f.span = from(lo);
                fields.push_back(f);
            });
        }
        st->fields = to_span(*arena_, fields);
        if (eat(Kind::KwInvariant)) {
            st->invariant = head_expr();
        }
        return st;
    }

    // enum ident [ generics ] "{" variant { SEP variant } "}"  (W3)
    ast::Item* enum_item() {
        bump(); // enum
        const auto name = item_name("an enum name");
        if (!name) {
            return node<ast::Item>(ast::ItemKind::Error, {});
        }
        auto* en = node<ast::EnumItem>(ast::ItemKind::Enum, {});
        en->name = *name;
        const Generics g = generics();
        en->type_params = g.params;
        en->const_params = g.consts;
        en->bounds = g.bounds;
        std::vector<ast::Variant> variants;
        if (expect(Kind::LBrace)) {
            braced_elements({"a variant name", "`}`"}, false,
                            [&](std::uint32_t lo) { variants.push_back(variant(lo)); });
        }
        en->variants = to_span(*arena_, variants);
        return en;
    }

    // variant = ident [ "(" type { "," type } ")" ]
    ast::Variant variant(std::uint32_t lo) {
        ast::Variant v;
        v.name = ident();
        std::vector<const ast::Type*> payload;
        if (on_line() && eat(Kind::LParen)) {
            while (!at(Kind::RParen) && !at(Kind::Eof)) {
                payload.push_back(type());
                if (!eat(Kind::Comma)) {
                    break;
                }
            }
            close_list(Kind::RParen, {"`,`", "`)`"});
        }
        v.payload = to_span(*arena_, payload);
        v.span = from(lo);
        return v;
    }

    // type ident "=" type [ "where" expr ]  (W3)
    ast::Item* alias_item() {
        bump(); // type
        const auto name = item_name("a type name");
        if (!name) {
            return node<ast::Item>(ast::ItemKind::Error, {});
        }
        auto* al = node<ast::AliasItem>(ast::ItemKind::Alias, {});
        al->name = *name;
        al->type = expect(Kind::Eq) ? type() : node<ast::Type>(ast::TypeKind::Error, here_empty());
        if (eat(Kind::KwWhere)) {
            al->where = head_expr();
        }
        return al;
    }

    // impl [ path "for" ] type "{" { item } "}"  (W3; `Trait for` is W4)
    ast::Item* impl_item() {
        bump(); // impl
        auto* im = node<ast::ImplItem>(ast::ItemKind::Impl, {});
        const Generics g = generics();
        im->type_params = g.params;
        im->const_params = g.consts;
        im->bounds = g.bounds;
        const ast::Type* first = type();
        if (on_line() && eat(Kind::KwFor)) {
            if (first->kind == ast::TypeKind::Named) {
                im->trait_path = ast::as<ast::NamedType>(*first).path;
            }
            im->type = type();
        } else {
            im->type = first;
        }
        std::vector<const ast::Item*> items;
        if (expect(Kind::LBrace)) {
            if (too_deep()) { // `impl A {` inside `impl A {`, without end: items nest too
                              // (BUG-0071)
                eat(Kind::RBrace);
                return im;
            }
            const Nest nest(depth_);
            ++impl_depth_;
            while (!at(Kind::RBrace) && !at(Kind::Eof)) {
                // keel-syntax(7): an impl's items are indented; one in the first column is the next
                // top-level item, so this impl's `}` was lost.
                if (at_item_line() && lex::in_first_column(peek())) {
                    report(Code::P0002,
                           "expected `}` to close the impl, found `" +
                               std::string(lex::spelling(kind())) + "`",
                           peek().span,
                           "indent the impl's items, or close the impl with `}` before this item");
                    owed_impl_close_ = true;
                    --impl_depth_;
                    im->items = to_span(*arena_, items);
                    return im;
                }
                const std::size_t before = pos_;
                if (const ast::Item* inner = item()) {
                    items.push_back(inner);
                }
                if (pos_ == before) {
                    bump();
                }
            }
            --impl_depth_;
            line_start_ = pos_; // describe the closer itself
            close_list(Kind::RBrace, {"`}`"});
        }
        im->items = to_span(*arena_, items);
        return im;
    }

    // test string block  (W3)
    ast::Item* test_item() {
        bump(); // test
        auto* te = node<ast::TestItem>(ast::ItemKind::Test, {});
        if (!on_line() || !at(Kind::Str)) {
            expected({"the test's name as a string"});
            sync_item();
            return node<ast::Item>(ast::ItemKind::Error, {});
        }
        te->name = bump().text;
        te->body = block();
        return te;
    }

    // const ident ":" type "=" expr  (W2)
    ast::Item* const_item() {
        bump(); // const
        auto* c = node<ast::ConstItem>(ast::ItemKind::Const, {});
        if (on_line() && at(Kind::Underscore)) {
            return static_assertion(c);
        }
        if (!on_line() || !at(Kind::Ident)) {
            expected({"a constant name"});
            sync_item();
            return node<ast::Item>(ast::ItemKind::Error, {});
        }
        c->name = ident();
        c->type =
            expect(Kind::Colon) ? type() : node<ast::Type>(ast::TypeKind::Error, here_empty());
        c->value = on_line() && eat(Kind::Eq) ? expr() : (expected({"`=`"}), error_expr());
        return c;
    }

    // "const" "_" [ ":" type ] "=" "assert" "(" expr ")": checked when compiled (keel-layout(7)).
    ast::Item* static_assertion(ast::ConstItem* c) {
        const lex::Token u = bump(); // _
        c->name = ast::Ident{u.text.valid() ? u.text : names_->find("_"), u.span};
        c->is_assert = true;
        if (on_line() && eat(Kind::Colon)) {
            c->type = type();
        }
        if (!on_line() || !eat(Kind::Eq)) {
            expected({"`=`"});
            c->value = error_expr();
            return c;
        }
        if (!on_line() || !at(Kind::KwAssert)) {
            report(Code::P0002, "a `const _` holds a static assertion, found " + found(),
                   std::nullopt, "write `const _ = assert(cond)` (keel-layout(7) STATIC CHECKS)");
            c->value = error_expr();
            return c;
        }
        bump(); // assert
        if (!on_line() || !eat(Kind::LParen)) {
            expected({"`(` after `assert`"});
            c->value = error_expr();
            return c;
        }
        c->value = open_expr();
        close_list(Kind::RParen, {"`)`"});
        return c;
    }

    // "use" path [ "." "{" ident { "," ident } "}" ]  (keel-modules(7))
    ast::Item* use() {
        bump(); // use
        auto* u = node<ast::UseItem>(ast::ItemKind::Use, {});
        std::vector<ast::Ident> segments;
        while (true) {
            // `spec` names a module after a `.`: `use std.spec.{sorted}` (std.spec(3))
            const bool keyword_segment = !segments.empty() && at(Kind::KwSpec);
            if (!on_line() || (!at(Kind::Ident) && !keyword_segment)) {
                expected({"a name"});
                break;
            }
            if (keyword_segment) {
                const lex::Token t = bump();
                segments.push_back(ast::Ident{names_->find("spec"), t.span});
            } else {
                segments.push_back(ident());
            }
            if (!on_line() || !eat(Kind::Dot)) {
                break;
            }
            if (on_line() && eat(Kind::LBrace)) { // `use a.b.{x, y}`
                u->braces = true;
                u->names = names_in_braces();
                break;
            }
        }
        u->path = to_span(*arena_, segments);
        return u;
    }

    // ident { "," ident } [ "," ] "}", after the "{"
    std::span<const ast::Ident> names_in_braces() {
        std::vector<ast::Ident> names;
        while (!at(Kind::RBrace)) {
            if (!at(Kind::Ident)) {
                expected({"a name"});
                return to_span(*arena_, names);
            }
            names.push_back(ident());
            if (!eat(Kind::Comma)) {
                break;
            }
        }
        if (names.empty()) {
            expected({"a name"});
        }
        if (!eat(Kind::RBrace)) {
            expected({"`}`"});
        }
        return to_span(*arena_, names);
    }

    // ident { "." ident }; an empty span after an error.
    // With `at_line_start`, the first segment may begin a line (a match arm's pattern).
    std::span<const ast::Ident> path(bool at_line_start = false) {
        std::vector<ast::Ident> segments;
        while (true) {
            const bool may_break = at_line_start && segments.empty();
            if ((!may_break && !on_line()) || !at(Kind::Ident)) {
                expected({"a name"});
                return to_span(*arena_, segments);
            }
            segments.push_back(ident());
            if (!on_line() || !eat(Kind::Dot)) {
                return to_span(*arena_, segments);
            }
        }
    }

    // [ "spec" ] ( "fn" | "lemma" ) ...  (modes: W3)
    // Where an item should start, something else: P0002, and skip to the next item.
    ast::Item* not_an_item(std::uint32_t lo, bool is_pub) {
        std::string help;
        if (at(Kind::Ident)) {
            if (const auto kw = misspelled(names_->str(peek().text), {"fn", "use", "pub"})) {
                help = "did you mean `" + std::string(*kw) + "`?";
            }
        }
        report(Code::P0002,
               std::string("expected ") +
                   (is_pub ? "`fn`, `spec`, `lemma`, `law`, `const`, `extern`, `struct`, "
                             "`enum`, `type` or `trait`"
                           : "an item (`fn`, `spec`, `lemma`, `law`, `const`, `extern`, `use`, "
                             "`struct`, `enum`, `type`, `trait`, `impl` or `test`)") +
                   ", found " + found(),
               std::nullopt, help);
        sync_item();
        return node<ast::Item>(ast::ItemKind::Error, from(lo));
    }

    // { "@" ident [ "(" [ expr { "," expr } ] ")" ] }: the attributes before an item
    // (keel-syntax(7)). What each means is the checker's business (keel-layout(7)).
    std::span<const ast::Attr> attrs() {
        std::vector<ast::Attr> out;
        while (at(Kind::At)) {
            const std::uint32_t lo = start();
            bump();
            if (!on_line() || !at(Kind::Ident)) {
                expected({"an attribute name"});
                continue;
            }
            ast::Attr a;
            a.name = ident();
            if (on_line() && eat(Kind::LParen)) {
                std::vector<const ast::Expr*> args;
                while (!at(Kind::RParen) && !at(Kind::Eof)) {
                    args.push_back(open_expr());
                    if (!eat(Kind::Comma)) {
                        break;
                    }
                }
                close_list(Kind::RParen, {"`,`", "`)`"});
                a.args = to_span(*arena_, args);
            }
            a.span = from(lo);
            out.push_back(a);
        }
        return to_span(*arena_, out);
    }

    // "extern" string fn_sig: a C function's declaration (keel-trusted(7) EXTERN C). The ABI and
    // the signature are the checker's to judge; only a `...` is the parser's.
    ast::Item* extern_fn() {
        bump(); // extern
        Symbol abi;
        Span abi_span = here_empty();
        if (on_line() && at(Kind::Str)) {
            abi_span = peek().span;
            abi = bump().text;
        } else {
            expected({"an ABI string (`\"C\"`)"});
        }
        if (!on_line() || !at(Kind::KwFn)) {
            expected({"`fn`"});
            sync_item();
            return node<ast::Item>(ast::ItemKind::Error, {});
        }
        extern_ = true;
        extern_abi_ = abi;
        extern_abi_span_ = abi_span;
        ast::Item* f = fn(); // it marks the FnItem extern, with the ABI
        extern_ = false;
        return f;
    }

    ast::Item* fn() {
        const bool is_spec = eat(Kind::KwSpec);
        const bool same_line = !is_spec || on_line(); // `spec` and its `fn` share a line
        const bool is_lemma = same_line && at(Kind::KwLemma);
        if (!is_lemma && !(same_line && at(Kind::KwFn))) { // `spec` alone
            expected({"`fn`", "`lemma`"});
            sync_item();
            return node<ast::Item>(ast::ItemKind::Error, {});
        }
        bump(); // fn or lemma
        auto* f = node<ast::FnItem>(ast::ItemKind::Fn, {});
        f->is_spec = is_spec;
        f->is_lemma = is_lemma;
        f->is_extern = extern_;
        f->abi = extern_ ? extern_abi_ : Symbol{};
        f->abi_span = extern_ ? extern_abi_span_ : Span{};
        if (!on_line() || !at(Kind::Ident)) {
            expected({"a function name"});
            sync_item();
            return node<ast::Item>(ast::ItemKind::Error, {});
        }
        f->name = ident();
        const Generics g = generics();
        f->type_params = g.params;
        f->const_params = g.consts;
        f->bounds = g.bounds;
        f->params = params();
        if (eat(Kind::Arrow)) {
            f->ret = type();
        }
        f->contracts = contracts();
        if (eat(Kind::Eq)) {
            f->expr_body = true;
            f->body = expr();
        } else if (at(Kind::LBrace)) {
            f->body = block();
        } else if (trait_depth_ > 0 || trusted_ || extern_) {
            f->body = nullptr; // a trait's method, a trusted fn the compiler implements, an extern
        } else {
            missing_body(*f);
            f->body = error_expr(); // junk lines after it are skipped by item() at module level
        }
        return f;
    }

    // [ "<" gparam { "," gparam } ">" ], gparam = ident [ ":" ident { "+" ident } ]
    // | "const" ident ":" type: a generic's type parameters and their bounds, and its const
    // parameters (keel-generics(7)).
    struct Generics {
        std::span<const ast::Ident> params;
        std::span<const ast::TypeBound> bounds;
        std::span<const ast::ConstParam> consts;
    };
    Generics generics() {
        std::vector<ast::Ident> names;
        std::vector<ast::TypeBound> bounds;
        std::vector<ast::ConstParam> consts;
        if (!on_line() || !eat(Kind::Lt)) {
            return {};
        }
        while (at(Kind::Ident) || at(Kind::KwConst)) {
            if (eat(Kind::KwConst)) { // `const N: usize` (KEEL-125)
                if (!at(Kind::Ident)) {
                    expected({"a const parameter's name"});
                    break;
                }
                const ast::Ident name = ident();
                const ast::Type* t = nullptr;
                if (expect(Kind::Colon)) {
                    t = type();
                } else {
                    t = node<ast::Type>(ast::TypeKind::Error, here_empty());
                }
                consts.push_back({static_cast<std::uint32_t>(names.size()), t});
                names.push_back(name);
                if (!eat(Kind::Comma)) {
                    break;
                }
                continue;
            }
            names.push_back(ident());
            bool more = eat(Kind::Colon); // `T: Ord + Copy`
            while (more) {
                if (!at(Kind::Ident)) {
                    expected({"a bound (`Eq`, `Ord` or `Copy`)"});
                    break;
                }
                bounds.push_back({static_cast<std::uint32_t>(names.size() - 1), ident()});
                more = eat(Kind::Plus);
            }
            if (!eat(Kind::Comma)) {
                break;
            }
        }
        if (names.empty()) {
            expected({"a type parameter"});
        }
        if (!eat(Kind::Gt)) {
            expected({"`>`"});
        }
        return {to_span(*arena_, names), to_span(*arena_, bounds), to_span(*arena_, consts)};
    }

    // No `=` or `{` where the body should start. A misspelled contract keyword on the next line
    // (`require x > 0`) gets its own message at the word, with a hint.
    void missing_body(const ast::FnItem& f) {
        if (at(Kind::Ident)) {
            const std::string_view word = names_->str(peek().text);
            if (const auto kw = misspelled(word, {"requires", "ensures", "decreases"})) {
                const Span at_word = peek().span;
                report(Code::P0002,
                       "expected a contract, `=` or `{`, found `" + std::string(word) + "`",
                       at_word, "did you mean `" + std::string(*kw) + "`?");
                return;
            }
        }
        if (f.ret == nullptr && f.contracts.empty()) {
            expected({"`->`", "a contract", "`=`", "`{`"});
        } else {
            expected({"a contract", "`=`", "`{`"});
        }
    }

    // `( name: T, ... )`. A function's list may also hold `self`; a quantifier's may not, because
    // its binders are `name: type` (keel-spec(7)) and every later stage reads their types
    // (BUG-0024: `forall (self): true` left a binder with no type, and crashed the walker, the
    // resolver and the checker).
    std::span<const ast::Param> params(bool allow_self = true) {
        std::vector<ast::Param> out;
        if (!expect(Kind::LParen)) {
            return {};
        }
        while (!at(Kind::RParen) && !at(Kind::Eof)) {
            const std::uint32_t lo = start();
            const std::optional<ast::SelfKind> self =
                allow_self ? self_param() : std::optional<ast::SelfKind>();
            if (self) { // self, &self, &mut self (W3)
                ast::Param p;
                p.self_kind = *self;
                p.span = from(lo);
                out.push_back(p);
            } else if (extern_ && at(Kind::DotDot)) { // `...`: `..` then `.`
                report(Code::P0002, "variadic C functions are not supported", peek().span,
                       "declare a fixed-arity wrapper written in C as the extern "
                       "(keel-trusted(7) EXTERN C)");
                skip_in_list(Kind::RParen);
            } else if (!at(Kind::Ident)) {
                expected({"a parameter name", "`)`"});
                skip_in_list(Kind::RParen);
            } else {
                ast::Param p;
                p.name = ident();
                // `a u32`: report the missing `:` once, then read the type that is clearly there.
                const bool colon = expect(Kind::Colon);
                p.type = colon || (on_line() && at(Kind::Ident))
                             ? type()
                             : node<ast::Type>(ast::TypeKind::Error, here_empty());
                p.span = from(lo);
                out.push_back(p);
            }
            if (!eat(Kind::Comma)) {
                break;
            }
            quiet_ = false; // a `,` resynchronizes: the next element's mistakes are its own
        }
        if (!eat(Kind::RParen)) {
            expected({"`,`", "`)`"});
            skip_in_list(Kind::RParen);
            eat(Kind::RParen);
        }
        return to_span(*arena_, out);
    }

    std::optional<ast::SelfKind> self_param() {
        if (eat(Kind::KwSelf)) {
            return ast::SelfKind::Value;
        }
        if (at(Kind::Amp) && peek(1).kind == Kind::KwSelf) {
            bump();
            bump();
            return ast::SelfKind::Ref;
        }
        if (at(Kind::Amp) && peek(1).kind == Kind::KwMut && peek(2).kind == Kind::KwSelf) {
            bump();
            bump();
            bump();
            return ast::SelfKind::RefMut;
        }
        return std::nullopt;
    }

    // Inside ( ) or [ ]: skip to the next `,` or the closer at this depth.
    void skip_in_list(Kind closer) {
        int depth = 0;
        while (!at(Kind::Eof)) {
            if (depth == 0 && (at(Kind::Comma) || at(closer))) {
                return;
            }
            if (at_item_line() ||
                (depth == 0 && at_break() && (at(Kind::LBrace) || starts_item(kind())))) {
                return; // the list was never closed; let the caller report it
            }
            const Kind k = bump().kind;
            depth += (k == Kind::LParen || k == Kind::LBracket || k == Kind::LBrace) ? 1 : 0;
            depth -= (k == Kind::RParen || k == Kind::RBracket || k == Kind::RBrace) ? 1 : 0;
        }
    }

    std::span<const ast::Contract> contracts() {
        std::vector<ast::Contract> out;
        while (is_contract_keyword(kind()) || at(Kind::KwInvariant)) {
            const std::uint32_t lo = start();
            if (at(Kind::KwInvariant)) {
                report(Code::P0004, "`invariant` belongs to loops and structs, not functions");
                bump();
                (void)expr();
                continue;
            }
            ast::Contract c;
            const Kind k = bump().kind;
            c.kind = ast::ContractKind::Decreases;
            if (k == Kind::KwRequires) {
                c.kind = ast::ContractKind::Requires;
            } else if (k == Kind::KwEnsures) {
                c.kind = ast::ContractKind::Ensures;
            }
            c.expr = head_expr();
            c.span = from(lo);
            out.push_back(c);
        }
        return to_span(*arena_, out);
    }

    // ---- Types

    // `>` closing type arguments (keel-syntax(7) TYPES). A `>>`, `>=` or `>>=` begins with it:
    // it closes this level and the rest of the token is left as the current one, a `>` closing
    // the enclosing level (`Option<Option<u8>>`) or the `=` of a body (`-> Option<u32>= None`).
    void close_angle() {
        if (eat(Kind::Gt)) {
            return;
        }
        Kind rest = Kind::Eof;
        if (at(Kind::GtEq)) {
            rest = Kind::Eq;
        } else if (at(Kind::Shr) && angle_depth_ >= 2) {
            rest = Kind::Gt;
        } else if (at(Kind::ShrEq) && angle_depth_ >= 2) {
            rest = Kind::GtEq;
        }
        if (rest == Kind::Eof) {
            expected({"`,`", "`>`"}); // a `>>` with one level open closes nothing: nothing is owed
            eat(Kind::Shr);
            return;
        }
        lex::Token left = peek(); // a copy: peek() may be the rest of an earlier split
        left.kind = rest;
        ++left.span.lo; // (a break is never inside a token: `at_break`)
        rest_ = left;
    }

    [[nodiscard]] bool closes_angle() const {
        return at(Kind::Gt) || at(Kind::Shr) || at(Kind::GtEq) || at(Kind::ShrEq);
    }

    // A cast's target is a plain path: `x as u8 < y` compares, it never opens type arguments.
    const ast::Type* cast_type() { return type(false); }

    // A path type, with its type arguments: `u32`, `Option<u32>` (W3).
    // garg = type | int: a type argument, or a const argument written as a literal (KEEL-125).
    const ast::Type* type_arg() {
        if (on_line() && at(Kind::Int)) {
            const std::uint32_t lo = start();
            auto* c = node<ast::ConstArgType>(ast::TypeKind::ConstArg, {});
            c->value = literal(ast::ExprKind::Int);
            c->span = from(lo);
            return c;
        }
        return type();
    }

    const ast::Type* named_type(std::uint32_t lo, bool type_args_ok) {
        auto* t = node<ast::NamedType>(ast::TypeKind::Named, {});
        t->path = path();
        if (type_args_ok && on_line() && at(Kind::Lt)) {
            bump();
            ++angle_depth_;
            std::vector<const ast::Type*> args;
            while (!closes_angle() && !at(Kind::Eof)) {
                args.push_back(type_arg());
                if (!eat(Kind::Comma)) {
                    break;
                }
            }
            close_angle();
            --angle_depth_;
            t->args = to_span(*arena_, args);
        }
        t->span = from(lo);
        return t;
    }

    const ast::Type* type(bool type_args_ok = true) {
        if (too_deep()) { // `&&&… u8` and `Option<Option<…>>` recurse here (BUG-0071)
            return node<ast::Type>(ast::TypeKind::Error, here_empty());
        }
        const Nest nest(depth_);
        const std::uint32_t lo = start();
        if (on_line() && at(Kind::Ident)) {
            return named_type(lo, type_args_ok);
        }

        if (on_line() && at(Kind::Star)) { // *T, *mut T (W5, keel-trusted(7))
            bump();
            auto* r = node<ast::PtrType>(ast::TypeKind::Ptr, {});
            r->is_mut = on_line() && eat(Kind::KwMut);
            r->inner = type();
            r->span = from(lo);
            return r;
        }
        if (on_line() && at(Kind::Amp)) { // &T, &mut T (W2)
            bump();
            auto* r = node<ast::RefType>(ast::TypeKind::Ref, {});
            r->is_mut = on_line() && eat(Kind::KwMut);
            r->inner = type();
            r->span = from(lo);
            return r;
        }
        if (on_line() && at(Kind::LBracket)) { // [T; n] or [T] (W2)
            bump();
            const ast::Type* elem = type();
            if (eat(Kind::Semi)) {
                auto* a = node<ast::ArrayType>(ast::TypeKind::Array, {});
                a->elem = elem;
                a->len = open_expr();
                close_list(Kind::RBracket, {"`]`"});
                a->span = from(lo);
                return a;
            }
            close_list(Kind::RBracket, {"`;`", "`]`"});
            auto* sl = node<ast::SliceType>(ast::TypeKind::Slice, {});
            sl->elem = elem;
            sl->span = from(lo);
            return sl;
        }
        if (on_line() && eat(Kind::KwNever)) {
            return node<ast::Type>(ast::TypeKind::Never, from(lo));
        }
        if (on_line() && at(Kind::LParen) && peek(1).kind == Kind::RParen) {
            bump();
            bump();
            return node<ast::Type>(ast::TypeKind::Unit, from(lo));
        }
        expected({"a type"});
        return node<ast::Type>(ast::TypeKind::Error, here_empty());
    }

    // ---- Blocks and statements

    const ast::BlockExpr* block() {
        if (too_deep()) {
            return node<ast::BlockExpr>(ast::ExprKind::Block, here_empty());
        }
        const Nest nest(depth_);
        const std::uint32_t lo = start();
        const Span open = peek().span;
        auto* b = node<ast::BlockExpr>(ast::ExprKind::Block, {});
        if (!eat(Kind::LBrace)) {
            expected({"`{`"});
            b->span = here_empty();
            return b;
        }
        const StructLits yes(no_struct_, false);
        std::vector<const ast::Stmt*> stmts;
        while (!at(Kind::RBrace) && !at(Kind::Eof) && !at_item_line()) {
            const std::size_t before = pos_;
            ast::Stmt* s = stmt();
            stmts.push_back(s);
            if (at(Kind::RBrace) || at(Kind::Eof) || at_item_line()) {
                break;
            }
            if (eat(Kind::Semi)) {
                if (s == last_expr_stmt_) {
                    last_expr_stmt_->semicolon = true;
                }
                continue;
            }
            if (!at_break()) {
                missing_separator(*s);
            }
            KEEL_ASSERT(pos_ != before,
                        "a statement made no progress (PARSE-003)"); // as in module()
            if (pos_ == before) {
                bump();
            }
        }
        if (!eat(Kind::RBrace) && !quiet_ &&
            last_error_pos_ != pos_) { // quiet: fallout of an earlier error
            last_error_pos_ = pos_;
            quiet_ = true;
            Diagnostic d(Code::P0002, here_empty(), "expected `}`, found " + found());
            d.with_label(open, "this block is not closed");
            diags_->report(std::move(d));
        }
        if (!stmts.empty() && stmts.back()->kind == ast::StmtKind::Expr &&
            !ast::as<ast::ExprStmt>(*stmts.back()).semicolon) {
            b->tail = ast::as<ast::ExprStmt>(*stmts.back()).expr;
            stmts.pop_back();
        }
        b->stmts = to_span(*arena_, stmts);
        b->span = from(lo);
        return b;
    }

    // Two statements on one line. If the first is a lone name one edit from a statement keyword
    // (`lte x = 1`), the user meant the keyword: say so.
    void missing_separator(const ast::Stmt& s) {
        std::string help;
        if (&s == last_expr_stmt_ && last_expr_stmt_->expr->kind == ast::ExprKind::Name) {
            const std::string_view word =
                names_->str(ast::as<ast::NameExpr>(*last_expr_stmt_->expr).name);
            if (const auto kw = misspelled(word, {"let", "var", "return", "assert"})) {
                help = "did you mean `" + std::string(*kw) + "`?";
            }
        }
        report(Code::P0002, "expected `;` or a new line, found " + found(), std::nullopt, help);
        sync_statement();
        eat(Kind::Semi);
    }

    ast::Stmt* stmt() {
        line_start_ = pos_;
        quiet_ = false;
        const std::uint32_t lo = start();
        while (at(Kind::Doc)) {
            bump(); // a doc comment inside a body documents nothing; treat it as a comment
        }
        const Kind k = kind();
        if (k == Kind::KwLet || k == Kind::KwVar) {
            return binding(lo);
        }
        if (k == Kind::KwGhost || k == Kind::KwReveal) {
            return spec_stmt(lo);
        }
        if (k == Kind::KwReturn) {
            bump();
            auto* r = node<ast::ReturnStmt>(ast::StmtKind::Return, {});
            if (on_line() && !at(Kind::RBrace) && !at(Kind::Semi)) {
                r->value = expr();
            }
            r->span = from(lo);
            return r;
        }
        if (k == Kind::KwWhile || k == Kind::KwFor) {
            return loop_stmt(lo);
        }
        if (k == Kind::KwBreak || k == Kind::KwContinue) {
            bump();
            return node<ast::Stmt>(
                k == Kind::KwBreak ? ast::StmtKind::Break : ast::StmtKind::Continue, from(lo));
        }
        if (k == Kind::KwAssert) {
            bump();
            auto* a = node<ast::AssertStmt>(ast::StmtKind::Assert, {});
            a->cond = expr();
            a->span = from(lo);
            return a;
        }
        if (k == Kind::KwAssume) { // keel-trusted(7)
            bump();
            auto* a = node<ast::AssumeStmt>(ast::StmtKind::Assume, {});
            a->cond = expr();
            a->span = from(lo);
            return a;
        }
        if (k == Kind::KwTrusted &&
            peek(1).kind == Kind::LBrace) { // trusted { ... } (keel-trusted(7))
            bump();
            auto* t = node<ast::TrustedStmt>(ast::StmtKind::Trusted, {});
            t->body = block();
            t->span = from(lo);
            return t;
        }
        if (is_contract_keyword(k) || k == Kind::KwInvariant) {
            report(Code::P0004, quoted(lex::spelling(k)) +
                                    " inside a block: contracts go between the "
                                    "signature and the body");
            sync_statement();
            return node<ast::Stmt>(ast::StmtKind::Error, from(lo));
        }
        const ast::Expr* e = expr();
        if (on_line()) {
            if (const auto op = assign_op(kind())) {
                bump();
                auto* a = node<ast::AssignStmt>(ast::StmtKind::Assign, {});
                a->op = *op;
                a->place = e;
                a->value = expr();
                a->span = from_operand(*e);
                return a;
            }
        }
        if (e->kind == ast::ExprKind::Error) {
            sync_statement();
        }
        auto* s = node<ast::ExprStmt>(ast::StmtKind::Expr, from_operand(*e));
        s->expr = e;
        last_expr_stmt_ = s;
        return s;
    }

    // { "invariant" expr | "decreases" expr } after a loop's header. A function contract here is
    // P0004: loops take `invariant` and `decreases`.
    std::span<const ast::LoopClause> loop_clauses() {
        std::vector<ast::LoopClause> out;
        while (at(Kind::KwInvariant) || at(Kind::KwDecreases) || at(Kind::KwRequires) ||
               at(Kind::KwEnsures)) {
            const std::uint32_t lo = start();
            if (at(Kind::KwRequires) || at(Kind::KwEnsures)) {
                report(Code::P0004, quoted(lex::spelling(kind())) +
                                        " on a loop: loops take `invariant` and `decreases`; "
                                        "contracts belong to functions");
                bump();
                (void)expr();
                continue;
            }
            ast::LoopClause c;
            c.kind = bump().kind == Kind::KwInvariant ? ast::LoopClauseKind::Invariant
                                                      : ast::LoopClauseKind::Decreases;
            c.expr = head_expr();
            c.span = from(lo);
            out.push_back(c);
        }
        return to_span(*arena_, out);
    }

    // while expr { loop_clause } block  |  for ident in expr { loop_clause } block  (W2)
    ast::Stmt* loop_stmt(std::uint32_t lo) {
        if (bump().kind == Kind::KwWhile) {
            auto* w = node<ast::WhileStmt>(ast::StmtKind::While, {});
            w->cond = head_expr();
            w->clauses = loop_clauses();
            w->body = block();
            w->span = from(lo);
            return w;
        }
        auto* f = node<ast::ForStmt>(ast::StmtKind::For, {});
        if (!on_line() || !at(Kind::Ident)) {
            expected({"a loop variable"});
            sync_statement();
            return node<ast::Stmt>(ast::StmtKind::Error, from(lo));
        }
        f->var = ident();
        if (!expect(Kind::KwIn)) {
            sync_statement();
            return node<ast::Stmt>(ast::StmtKind::Error, from(lo));
        }
        f->range = head_expr();
        f->clauses = loop_clauses();
        f->body = block();
        f->span = from(lo);
        return f;
    }

    // "ghost" "let" ...  |  "reveal" path [ "with" "fuel" int ]  (W3)
    ast::Stmt* spec_stmt(std::uint32_t lo) {
        if (bump().kind == Kind::KwGhost) {
            if (!on_line() || !at(Kind::KwLet)) {
                expected({"`let` after `ghost`"});
                sync_statement();
                return node<ast::Stmt>(ast::StmtKind::Error, from(lo));
            }
            return binding(lo, true);
        }
        auto* r = node<ast::RevealStmt>(ast::StmtKind::Reveal, {});
        r->path = path();
        if (on_line() && eat(Kind::KwWith)) {
            if (!(on_line() && eat(Kind::KwFuel)) || !(on_line() && at(Kind::Int))) {
                expected({"`fuel` and a number"});
                sync_statement();
                return node<ast::Stmt>(ast::StmtKind::Error, from(lo));
            }
            r->fuel = bump().text;
        }
        r->span = from(lo);
        return r;
    }

    // let pattern [: type] = expr  |  var ident [: type] = expr
    ast::Stmt* binding(std::uint32_t lo, bool is_ghost = false) {
        const bool is_let = bump().kind == Kind::KwLet;
        ast::Ident name{};
        if (on_line() && at(Kind::Ident)) {
            name = ident();
        } else if (is_let && on_line() && at(Kind::Underscore)) {
            name.span = bump().span; // `_`: no name
        } else {
            expected({is_let ? "a name or `_`" : "a name"});
            sync_statement();
            return node<ast::Stmt>(ast::StmtKind::Error, from(lo));
        }
        const ast::Type* type = on_line() && eat(Kind::Colon) ? this->type() : nullptr;
        const ast::Expr* init = nullptr;
        if (on_line() && eat(Kind::Eq)) {
            init = expr();
        } else {
            expected(type == nullptr ? std::initializer_list<std::string_view>{"`:`", "`=`"}
                                     : std::initializer_list<std::string_view>{"`=`"});
            sync_statement();
            init = error_expr();
        }
        if (is_let) {
            auto* s = node<ast::LetStmt>(ast::StmtKind::Let, from(lo));
            s->name = name, s->type = type, s->init = init;
            s->is_ghost = is_ghost;
            return s;
        }
        auto* s = node<ast::VarStmt>(ast::StmtKind::Var, from(lo));
        s->name = name, s->type = type, s->init = init;
        return s;
    }

    // ---- Expressions: precedence climbing over kBinaryOps

    const ast::Expr* expr(int min_level = kLowestLevel) {
        if (too_deep()) {
            return error_expr();
        }
        const Nest nest(depth_);
        const ast::Expr* lhs = cast();
        while (on_line()) {
            const std::optional<BinaryOp> op = binary_op(kind());
            if (!op || op->level < min_level) {
                break;
            }
            if (op->assoc == Assoc::Chain) {
                lhs = comparison(lhs);
                continue;
            }
            const Span op_span = bump().span;
            const int next = op->assoc == Assoc::Right ? op->level : op->level + 1;
            const ast::Expr* rhs = expr(next);
            check_associativity(*op, op_span, *lhs, *rhs);
            auto* b = node<ast::BinaryExpr>(ast::ExprKind::Binary, from_operand(*lhs));
            b->op = op->op, b->op_span = op_span, b->lhs = lhs, b->rhs = rhs;
            lhs = b;
        }
        return lhs;
    }

    // a < b <= c: one comparison is Binary; two or more form a Chain (keel-syntax(7)).
    const ast::Expr* comparison(const ast::Expr* first) {
        std::vector<const ast::Expr*> operands{first};
        std::vector<BinOp> ops;
        std::vector<Span> op_spans;
        while (on_line()) {
            const std::optional<BinaryOp> op = binary_op(kind());
            if (!op || op->assoc != Assoc::Chain) {
                break;
            }
            op_spans.push_back(bump().span);
            ops.push_back(op->op);
            operands.push_back(expr(op->level + 1));
        }
        if (ops.size() == 1) {
            auto* b = node<ast::BinaryExpr>(ast::ExprKind::Binary, from_operand(*first));
            b->op = ops[0], b->op_span = op_spans[0], b->lhs = operands[0], b->rhs = operands[1];
            return b;
        }
        auto* c = node<ast::ChainExpr>(ast::ExprKind::Chain, from_operand(*first));
        c->operands = to_span(*arena_, operands);
        c->ops = to_span(*arena_, ops);
        c->op_spans = to_span(*arena_, op_spans);
        return c;
    }

    // P0005: `<==>` with an unparenthesized `==>`/`<==>` operand, or a range of a range.
    void check_associativity(const BinaryOp& op, Span op_span, const ast::Expr& lhs,
                             const ast::Expr& rhs) {
        if (op.assoc != Assoc::None) {
            return;
        }
        const auto clashes = [&](const ast::Expr& e) {
            if (e.kind != ast::ExprKind::Binary) {
                return false;
            }
            const BinOp inner = ast::as<ast::BinaryExpr>(e).op;
            if (op.op == BinOp::Iff) {
                return inner == BinOp::Iff || inner == BinOp::Implies;
            }
            return inner == BinOp::Range || inner == BinOp::RangeIncl;
        };
        if ((clashes(lhs) || clashes(rhs)) && !quiet_) {
            quiet_ = true;
            const std::string what = op.op == BinOp::Iff
                                         ? "`<==>` cannot be combined with `==>` or `<==>`"
                                         : "ranges cannot be chained";
            Diagnostic d(Code::P0005, op_span, what + " without parentheses");
            d.with_help("add parentheses to say which you mean");
            diags_->report(std::move(d));
        }
    }

    // cast = prefix { "as" type }: level 13, left-associative.
    const ast::Expr* cast() {
        const ast::Expr* e = prefix();
        while (on_line() && at(Kind::KwAs)) {
            bump();
            auto* c = node<ast::CastExpr>(ast::ExprKind::Cast, {});
            c->value = e;
            c->type = cast_type();
            c->span = from_operand(*e);
            e = c;
        }
        return e;
    }

    // prefix = { "-" | "!" | "*" | "&" [ "mut" ] } postfix: level 14, right-associative. An
    // operand may start a statement, so there is no break check here (see primary()).
    const ast::Expr* prefix() {
        std::optional<ast::UnOp> op;
        if (at(Kind::Minus)) {
            op = ast::UnOp::Neg;
        } else if (at(Kind::Bang)) {
            op = ast::UnOp::Not;
        } else if (at(Kind::Star)) {
            op = ast::UnOp::Deref;
        } else if (at(Kind::Amp)) {
            op = ast::UnOp::Ref;
        }
        if (!op) {
            return postfix();
        }
        if (too_deep()) { // `- - - … x` recurses here without passing through expr()
            return error_expr();
        }
        const Nest nest(depth_);
        const std::uint32_t lo = start();
        Span op_span = bump().span;

        if (*op == ast::UnOp::Ref && on_line() && at(Kind::KwMut)) {
            op = ast::UnOp::RefMut;
            op_span = op_span.merge(bump().span);
        }
        auto* u = node<ast::UnaryExpr>(ast::ExprKind::Unary, {});
        u->op = *op;
        u->op_span = op_span;
        u->operand = prefix();
        u->span = from(lo);
        return u;
    }

    // postfix = primary { "(" args ")" | "::" "<" types ">" "(" args ")" | "." ident | "[" expr "]"
    // | "?" }: level 15.
    const ast::Expr* postfix() {
        const ast::Expr* e = primary();
        while (on_line()) {
            const ast::Expr* next = postfix_step(*e);
            if (next == e) {
                return e;
            }
            e = next;
        }
        return e;
    }

    // `f::<u32>(x)`: type arguments, then the call (KEEL-027).
    const ast::Expr* type_args_call(const ast::Expr& e) {
        bump(); // ::
        std::vector<const ast::Type*> args;
        if (expect(Kind::Lt)) {
            ++angle_depth_;
            while (!closes_angle() && !at(Kind::Eof)) {
                args.push_back(type_arg());
                if (!eat(Kind::Comma)) {
                    break;
                }
            }
            close_angle();
            --angle_depth_;
        }
        if (!on_line() || !at(Kind::LParen)) {
            expected({"`(`: type arguments come just before a call's arguments"});
            return &e;
        }
        return call(e, to_span(*arena_, args));
    }

    // One postfix operator applied to `e`, or `e` itself when the next token is not one.
    const ast::Expr* postfix_step(const ast::Expr& e) {
        if (at(Kind::LBrace) && is_path(e)) {
            const bool shaped = peek(1).kind == Kind::Ident && peek(2).kind == Kind::Colon;
            if (!no_struct_) {
                return struct_literal(e);
            }
            if (shaped) { // `if Point { x: 1 } == p {`: say so, then read it anyway
                report(Code::P0003, "a struct literal here needs parentheses", e.span,
                       "write `(Path { ... })`: without them `{` starts the block");
                return struct_literal(e);
            }
            return &e; // `{` starts the block
        }
        if (at(Kind::LParen)) {
            return call(e);
        }
        if (at(Kind::ColonColon)) {
            return type_args_call(e);
        }
        if (at(Kind::LBracket)) {
            bump();
            auto* i = node<ast::IndexExpr>(ast::ExprKind::Index, {});
            i->base = &e;
            i->index = open_expr();
            close_list(Kind::RBracket, {"`]`"});
            i->span = from_operand(e);
            return i;
        }
        if (at(Kind::Question)) {
            bump();
            auto* t = node<ast::TryExpr>(ast::ExprKind::Try, from_operand(e));
            t->inner = &e;
            return t;
        }
        if (at(Kind::Dot)) {
            bump();
            if (!on_line() || !at(Kind::Ident)) {
                expected({"a field or method name"});
                return &e;
            }
            auto* f = node<ast::FieldExpr>(ast::ExprKind::Field, {});
            f->base = &e;
            f->field = ident();
            f->span = from_operand(e);
            return f;
        }
        return &e;
    }

    static bool is_path(const ast::Expr& e) {
        if (e.kind == ast::ExprKind::Name) {
            return true;
        }
        return e.kind == ast::ExprKind::Field && is_path(*ast::as<ast::FieldExpr>(e).base);
    }
    void path_of(const ast::Expr& e, std::vector<ast::Ident>& out) {
        if (e.kind == ast::ExprKind::Name) {
            out.push_back(ast::Ident{ast::as<ast::NameExpr>(e).name, e.span});
            return;
        }
        const auto& f = ast::as<ast::FieldExpr>(e);
        path_of(*f.base, out);
        out.push_back(f.field);
    }

    // Path "{" [ ident ":" expr { SEP ident ":" expr } ] "}"  (W3)
    const ast::Expr* struct_literal(const ast::Expr& path_expr) {
        bump(); // {
        const StructLits yes(no_struct_, false);
        std::vector<ast::Ident> segments;
        path_of(path_expr, segments);
        std::vector<ast::FieldInit> fields;
        braced_elements({"a field name", "`}`"}, false, [&](std::uint32_t lo) {
            ast::FieldInit f;
            f.name = ident();
            f.value = expect(Kind::Colon) ? expr() : error_expr();
            f.span = from(lo);
            fields.push_back(f);
        });
        auto* sl = node<ast::StructLitExpr>(ast::ExprKind::StructLit, from_operand(path_expr));
        sl->path = to_span(*arena_, segments);
        sl->fields = to_span(*arena_, fields);
        return sl;
    }

    // match expr "{" arm { SEP arm } "}"  (W3)
    const ast::Expr* match_expr() {
        const std::uint32_t lo = start();
        bump(); // match
        auto* m = node<ast::MatchExpr>(ast::ExprKind::Match, {});
        m->subject = head_expr();
        std::vector<ast::Arm> arms;
        if (expect(Kind::LBrace)) {
            const StructLits yes(no_struct_, false);
            while (!at(Kind::RBrace) && !at(Kind::Eof) && !at_item_line()) {
                const std::size_t progress_from = pos_;
                if (!arm(arms) && !skip_element(progress_from)) {
                    break; // not a pattern, and a closer that is not ours
                }
                if (!list_separator()) {
                    break;
                }
                KEEL_ASSERT(pos_ != progress_from, "a list element made no progress (PARSE-003)");
            }
            close_list(Kind::RBrace, {"`}`"});
        }
        m->arms = to_span(*arena_, arms);
        m->span = from(lo);
        return m;
    }

    // arm = pattern [ "if" expr ] "=>" expr. False, having consumed nothing, if no pattern is here.
    bool arm(std::vector<ast::Arm>& arms) {
        const std::size_t before = pos_;
        const std::uint32_t lo = start();
        ast::Arm a;
        a.pattern = pattern();
        if (pos_ == before) {
            return false;
        }
        if (on_line() && eat(Kind::KwIf)) {
            a.guard = expr();
        }
        a.body = expect(Kind::FatArrow) ? expr() : error_expr();
        a.span = from(lo);
        arms.push_back(a);
        return true;
    }

    // pattern = "_" | literal [ (".." | "..=") literal ] | path [ "(" patterns ")" | "{" fields
    // "}" ]  (W3)
    const ast::Pattern* pattern() {
        if (too_deep()) { // `A(A(A(…)))` recurses here (BUG-0071)
            return node<ast::Pattern>(ast::PatternKind::Error, here_empty());
        }
        const Nest nest(depth_);
        const std::uint32_t lo = start();
        if (eat(Kind::Underscore)) {
            return node<ast::Pattern>(ast::PatternKind::Wildcard, from(lo));
        }
        if (const ast::Expr* lit = pattern_literal()) {
            return literal_pattern(*lit, lo);
        }
        if (!at(Kind::Ident)) {
            expected({"a pattern"});
            return node<ast::Pattern>(ast::PatternKind::Error, here_empty());
        }
        const std::span<const ast::Ident> p = path(true);
        if (on_line() && eat(Kind::LParen)) {
            return tuple_pattern(p, lo);
        }
        if (on_line() && eat(Kind::LBrace)) {
            return struct_pattern(p, lo);
        }
        if (p.size() == 1) {
            auto* b = node<ast::BindingPattern>(ast::PatternKind::Binding, from(lo));
            b->name = p[0];
            return b;
        }
        auto* pp = node<ast::PathPattern>(ast::PatternKind::Path, from(lo));
        pp->path = p;
        return pp;
    }

    // A literal, or a range of two: `1`, `-1..9`, `b'a'..=b'z'`.
    const ast::Pattern* literal_pattern(const ast::Expr& lit, std::uint32_t lo) {
        if (!on_line() || !(at(Kind::DotDot) || at(Kind::DotDotEq))) {
            auto* l = node<ast::LiteralPattern>(ast::PatternKind::Literal, from(lo));
            l->value = &lit;
            return l;
        }
        auto* r = node<ast::RangePattern>(ast::PatternKind::Range, {});
        r->inclusive = bump().kind == Kind::DotDotEq;
        r->lo = &lit;
        r->hi = pattern_literal();
        if (r->hi == nullptr) {
            expected({"a literal"});
            r->hi = error_expr();
        }
        r->span = from(lo);
        return r;
    }

    // path "(" [ pattern { "," pattern } ] ")", after the `(`.
    const ast::Pattern* tuple_pattern(std::span<const ast::Ident> p, std::uint32_t lo) {
        std::vector<const ast::Pattern*> elems;
        while (!at(Kind::RParen) && !at(Kind::Eof)) {
            elems.push_back(pattern());
            if (!eat(Kind::Comma)) {
                break;
            }
        }
        close_list(Kind::RParen, {"`,`", "`)`"});
        auto* t = node<ast::TuplePattern>(ast::PatternKind::Tuple, {});
        t->path = p;
        t->elems = to_span(*arena_, elems);
        t->span = from(lo);
        return t;
    }

    // path "{" [ ident [ ":" pattern ] { "," ... } ] "}", after the `{`.
    const ast::Pattern* struct_pattern(std::span<const ast::Ident> p, std::uint32_t lo) {
        std::vector<ast::FieldPattern> fields;
        while (!at(Kind::RBrace) && !at(Kind::Eof)) {
            const std::uint32_t flo = start();
            if (!at(Kind::Ident)) {
                expected({"a field name", "`}`"});
                skip_in_list(Kind::RBrace);
            } else {
                ast::FieldPattern f;
                f.name = ident();
                f.pattern = on_line() && eat(Kind::Colon) ? pattern() : nullptr;
                f.span = from(flo);
                fields.push_back(f);
            }
            if (!eat(Kind::Comma)) {
                break;
            }
        }
        close_list(Kind::RBrace, {"`,`", "`}`"});
        auto* sp = node<ast::StructPattern>(ast::PatternKind::Struct, {});
        sp->path = p;
        sp->fields = to_span(*arena_, fields);
        sp->span = from(lo);
        return sp;
    }

    // A literal in a pattern: an int (maybe negated), string, byte or bool; null if none is here.
    const ast::Expr* pattern_literal() {
        const std::uint32_t lo = start();
        if (at(Kind::Minus) && peek(1).kind == Kind::Int) {
            bump();
            auto* u = node<ast::UnaryExpr>(ast::ExprKind::Unary, {});
            u->op = ast::UnOp::Neg;
            u->op_span = Span{file_, lo, prev_end()};
            u->operand = literal(ast::ExprKind::Int);
            u->span = from(lo);
            return u;
        }
        if (at(Kind::Int) || at(Kind::Str) || at(Kind::Byte) || at(Kind::KwTrue) ||
            at(Kind::KwFalse)) {
            return primary();
        }
        return nullptr;
    }

    // callee "(" [ expr { "," expr } [ "," ] ] ")"
    const ast::Expr* call(const ast::Expr& callee,
                          std::span<const ast::Type* const> type_args = {}) {
        bump(); // (
        std::vector<const ast::Expr*> args;
        while (!at(Kind::RParen) && !at(Kind::Eof)) {
            const ast::Expr* arg = open_expr();
            args.push_back(arg);
            if (arg->kind == ast::ExprKind::Error) {
                skip_in_list(Kind::RParen);
            }
            if (!eat(Kind::Comma)) {
                break;
            }
            quiet_ = false; // a `,` resynchronizes: the next element's mistakes are its own
        }
        close_list(Kind::RParen, {"`,`", "`)`"});
        auto* c = node<ast::CallExpr>(ast::ExprKind::Call, from_operand(callee));
        c->callee = &callee;
        c->type_args = type_args;
        c->args = to_span(*arena_, args);
        return c;
    }

    // Expects the closer of a list; on a mismatch reports what would fit and skips to the closer.
    void close_list(Kind closer, std::initializer_list<std::string_view> options) {
        if (!eat(closer)) {
            expected(options);
            skip_in_list(closer);
            eat(closer);
        }
    }

    const ast::Expr* primary() {
        const std::uint32_t lo = start();
        // No break check: an operand may follow a break (the start of a statement), and after an
        // operator rule 1 already keeps the line open. Only continuing tokens check on_line().
        const Kind k = kind();
        if (k == Kind::Int) {
            return literal(ast::ExprKind::Int);
        }
        if (k == Kind::Str) {
            return literal(ast::ExprKind::Str);
        }
        if (k == Kind::Byte) {
            return literal(ast::ExprKind::Byte);
        }
        if (k == Kind::KwTrue || k == Kind::KwFalse) {
            auto* b = node<ast::LitExpr>(ast::ExprKind::Bool, peek().span);
            b->value = bump().kind == Kind::KwTrue;
            return b;
        }
        if (k == Kind::Ident) {
            auto* n = node<ast::NameExpr>(ast::ExprKind::Name, peek().span);
            n->name = bump().text;
            return n;
        }
        if (k == Kind::KwSelf) {
            return node<ast::Expr>(ast::ExprKind::SelfValue, bump().span);
        }
        if (k == Kind::KwMatch) {
            return match_expr();
        }
        if (k == Kind::KwResult) {
            return node<ast::Expr>(ast::ExprKind::Result, bump().span);
        }
        if (k == Kind::LParen) {
            bump();
            auto* p = node<ast::ParenExpr>(ast::ExprKind::Paren, {});
            p->inner = open_expr();
            if (!eat(Kind::RParen)) {
                expected({"`)`"});
            }
            p->span = from(lo);
            return p;
        }
        if (k == Kind::KwIf) {
            return if_expr();
        }
        if (k == Kind::LBracket) {
            return array_literal();
        }
        if (k == Kind::KwOld) {
            bump();
            auto* o = node<ast::OldExpr>(ast::ExprKind::Old, {});
            if (!on_line() || !eat(Kind::LParen)) {
                expected({"`(` after `old`"});
                o->inner = error_expr();
            } else {
                o->inner = open_expr();
                close_list(Kind::RParen, {"`)`"});
            }
            o->span = from(lo);
            return o;
        }
        if (k == Kind::KwForall || k == Kind::KwExists) {
            return quantifier();
        }
        if (k == Kind::KwAsm) {
            return asm_expr();
        }
        if (k == Kind::LBrace) {
            return block();
        }
        if (k == Kind::Error) { // the lexer already reported it (L0001)
            quiet_ = true;
            bump();
            return node<ast::Expr>(ast::ExprKind::Error, from(lo));
        }
        report(Code::P0001, "expected an expression, found " + found());
        return error_expr();
    }

    // "asm" "(" string { "," asm_operand } ")" (keel-trusted(7) INLINE ASSEMBLY). The template
    // and the operands' meaning are the checker's.
    const ast::Expr* asm_expr() {
        const std::uint32_t lo = start();
        bump(); // asm
        auto* a = node<ast::AsmExpr>(ast::ExprKind::Asm, {});
        if (!on_line() || !eat(Kind::LParen)) {
            expected({"`(` after `asm`"});
            a->span = from(lo);
            return a;
        }
        if (at(Kind::Str)) {
            a->tmpl_span = peek().span;
            a->tmpl = bump().text;
        } else {
            expected({"the asm template, a string"});
        }
        std::vector<ast::AsmOperand> ops;
        while (eat(Kind::Comma) && !at(Kind::RParen)) {
            ops.push_back(asm_operand());
        }
        close_list(Kind::RParen, {"`,`", "`)`"});
        a->operands = to_span(*arena_, ops);
        a->span = from(lo);
        return a;
    }

    // ( "in" | "out" | "inout" ) "(" ( "reg" | string ) ")" expr  |  "clobber" "(" string ")"
    ast::AsmOperand asm_operand() {
        const std::uint32_t lo = start();
        ast::AsmOperand op;
        const std::string_view word =
            at(Kind::Ident) ? names_->str(peek().text) : std::string_view{};
        if (at(Kind::KwIn)) {
            op.dir = ast::AsmDir::In;
        } else if (word == "out") {
            op.dir = ast::AsmDir::Out;
        } else if (word == "inout") {
            op.dir = ast::AsmDir::InOut;
        } else if (word == "clobber") {
            op.dir = ast::AsmDir::Clobber;
        } else {
            expected({"an asm operand (`in`, `out`, `inout` or `clobber`)"});
            skip_in_list(Kind::RParen);
            op.span = from(lo);
            return op;
        }
        bump();
        if (!eat(Kind::LParen)) {
            expected({"`(`"});
            skip_in_list(Kind::RParen);
            op.span = from(lo);
            return op;
        }
        const bool class_ok = op.dir != ast::AsmDir::Clobber;
        if (at(Kind::Str)) {
            op.reg_span = peek().span;
            op.reg = bump().text;
        } else if (class_ok && at(Kind::Ident) && names_->str(peek().text) == "reg") {
            op.reg_span = bump().span;
        } else {
            expected(
                {class_ok ? "`reg` or a register name (`\"al\"`)" : "a clobber (`\"memory\"`)"});
        }
        close_list(Kind::RParen, {"`)`"});
        if (op.dir != ast::AsmDir::Clobber) {
            op.value = open_expr();
        }
        op.span = from(lo);
        return op;
    }

    // "[" [ expr { "," expr } [","] ] "]"  |  "[" expr ";" expr "]"  (W2)
    const ast::Expr* array_literal() {
        const std::uint32_t lo = start();
        bump(); // [
        std::vector<const ast::Expr*> elems;
        const StructLits yes(no_struct_, false);
        if (!at(Kind::RBracket)) {
            const ast::Expr* first = expr();
            if (eat(Kind::Semi)) {
                auto* r = node<ast::RepeatExpr>(ast::ExprKind::Repeat, {});
                r->value = first;
                r->count = expr();
                close_list(Kind::RBracket, {"`]`"});
                r->span = from(lo);
                return r;
            }
            elems.push_back(first);
            while (eat(Kind::Comma) && !at(Kind::RBracket)) {
                quiet_ = false; // a `,` resynchronizes
                elems.push_back(expr());
            }
        }
        close_list(Kind::RBracket, {"`,`", "`]`"});
        auto* a = node<ast::ArrayExpr>(ast::ExprKind::Array, {});
        a->elems = to_span(*arena_, elems);
        a->span = from(lo);
        return a;
    }

    // ("forall" | "exists") binder [ "@trigger" "(" expr ")" ] ":" expr  (W2)
    // binder = ident "in" expr | "(" ident ":" type { "," ident ":" type } ")"
    // The body is a whole expression, so it reaches as far as it can.
    const ast::Expr* quantifier() {
        const std::uint32_t lo = start();
        auto* q = node<ast::QuantExpr>(ast::ExprKind::Quant, {});
        q->is_forall = bump().kind == Kind::KwForall;
        if (at(Kind::LParen)) {
            q->typed = params(/*allow_self=*/false);
        } else if (on_line() && at(Kind::Ident)) {
            q->var = ident();
            q->range = expect(Kind::KwIn) ? expr() : error_expr();
        } else {
            expected({"a variable", "`(`"});
            q->body = error_expr();
            q->span = from(lo);
            return q;
        }
        if (on_line() && at(Kind::At)) {
            bump();
            if (on_line() && at(Kind::Ident) && names_->str(peek().text) == "trigger") {
                bump();
                if (expect(Kind::LParen)) {
                    q->trigger = open_expr();
                    close_list(Kind::RParen, {"`)`"});
                }
            } else {
                expected({"`trigger`"});
            }
        }
        q->body = expect(Kind::Colon) ? expr() : error_expr();
        q->span = from(lo);
        return q;
    }

    const ast::Expr* literal(ast::ExprKind k) {
        if (!lex::literal_closed(kind(), names_->str(peek().text))) {
            quiet_ = true; // L0002 already said it; what follows in this statement is fallout
        }
        auto* l = node<ast::LitExpr>(k, peek().span);
        l->text = bump().text;
        return l;
    }

    // if cond { } [else (if ... | { })]
    const ast::Expr* if_expr() {
        if (too_deep()) { // `else if` chains recurse here without passing through expr()
            return error_expr();
        }
        const Nest nest(depth_);
        const std::uint32_t lo = start();
        bump(); // if
        auto* i = node<ast::IfExpr>(ast::ExprKind::If, {});
        i->cond = head_expr();
        i->then = block();
        if (eat(Kind::KwElse)) {
            i->otherwise = at(Kind::KwIf) ? if_expr() : block();
        }
        i->span = from(lo);
        return i;
    }

    FileId file_;
    std::span<const lex::Token> tokens_;
    std::vector<bool> breaks_;
    const Interner* names_;
    Arena* arena_;
    DiagSink* diags_;
    std::size_t pos_ = 0;
    std::size_t last_error_pos_ = SIZE_MAX;
    bool quiet_ = false;     // an error in this statement was already reported (see report())
    bool no_struct_ = false; // `Path {` is a block, not a struct literal, here (see StructLits)
    int impl_depth_ = 0;
    int trait_depth_ = 0;  // inside a trait: a fn may have no body
    bool trusted_ = false; // a `trusted fn`: it may have no body (keel-trusted(7))
    bool extern_ = false;  // an extern "C" fn: it has no body, and no `...`
    Symbol extern_abi_;    // its ABI string, and where it is
    Span extern_abi_span_;
    bool owed_impl_close_ = false;   // an impl ended early at an unindented item (impl_item)
    int angle_depth_ = 0;            // type argument lists open around the current type
    std::optional<lex::Token> rest_; // the current token: the rest of one `close_angle` split
    std::size_t line_start_ = 0;     // token index where the current statement or item began
    int depth_ = 0;
    bool reported_depth_ = false;
    ast::ExprStmt* last_expr_stmt_ = nullptr; // the most recent expression statement, for its `;`
};

// NOLINTEND(misc-no-recursion)

} // namespace

const ast::Module& parse(FileId file, std::span<const lex::Token> tokens, const Interner& names,
                         Arena& arena, DiagSink& diags) {
    return Parser(file, tokens, names, arena, diags).module();
}

} // namespace keel::parse
