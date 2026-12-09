// Includes its own public header first, which proves the header is self-contained.
#include "keel/ast.h"

#include <array>
#include <cstddef>
#include <string>
#include <utility>

namespace keel::ast {

std::string_view spelling(BinOp op) {
    static constexpr std::array<std::string_view, 25> kSpelling = {
        "<==>", "==>", "||", "&&",  "==", "!=", "<",  "<=", ">", ">=", "|", "^", "&",
        "<<",   ">>",  "..", "..=", "+",  "-",  "+%", "-%", "*", "/",  "%", "*%"};
    return kSpelling.at(static_cast<std::size_t>(op));
}

OpInfo op_info(BinOp op) {
    static constexpr std::array<OpInfo, 25> kTable = {{
        {1, Assoc::None},  {2, Assoc::Right}, {3, Assoc::Left},  {4, Assoc::Left}, // <==> ==> || &&
        {5, Assoc::Chain}, {5, Assoc::Chain}, {5, Assoc::Chain}, {5, Assoc::Chain}, // == != < <=
        {5, Assoc::Chain}, {5, Assoc::Chain},                                       // > >=
        {6, Assoc::Left},  {7, Assoc::Left},  {8, Assoc::Left},                     // | ^ &
        {9, Assoc::Left},  {9, Assoc::Left},                                        // << >>
        {10, Assoc::None}, {10, Assoc::None},                                       // .. ..=
        {11, Assoc::Left}, {11, Assoc::Left}, {11, Assoc::Left}, {11, Assoc::Left}, // + - +% -%
        {12, Assoc::Left}, {12, Assoc::Left}, {12, Assoc::Left}, {12, Assoc::Left}, // * / % *%
    }};
    return kTable.at(static_cast<std::size_t>(op));
}

std::string_view spelling(AssignOp op) {
    static constexpr std::array<std::string_view, 11> kSpelling = {
        "=", "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", "<<=", ">>="};
    return kSpelling.at(static_cast<std::size_t>(op));
}

std::string_view spelling(UnOp op) {
    static constexpr std::array<std::string_view, 5> kSpelling = {"-", "!", "*", "&", "&mut"};
    return kSpelling.at(static_cast<std::size_t>(op));
}

std::string_view spelling(AsmDir dir) {
    static constexpr std::array<std::string_view, 4> kSpelling = {"in", "out", "inout", "clobber"};
    return kSpelling.at(static_cast<std::size_t>(dir));
}

namespace {

// NOLINTBEGIN(misc-no-recursion): tree depth is bounded by the parser's nesting limit (P0006)
// Visits every node in source order. Adding a node kind means adding a case here, and the
// -Wswitch-enum build fails until it is added, so neither --dump-ast nor the laws can miss it.
class Walker {
  public:
    Walker(const Interner& names, NodeFn visit, void* context)
        : names_(&names), visit_(visit), context_(context) {}

    void module(const Module& m) {
        emit("module", {}, m.span);
        nest([&] {
            for (const Item* item : m.items) {
                this->item(*item);
            }
        });
    }

  private:
    void emit(std::string_view kind, std::string label, Span span) {
        visit_(NodeInfo{kind, std::move(label), span, depth_}, context_);
    }
    template <class F> void nest(const F& body) {
        ++depth_;
        body();
        --depth_;
    }
    [[nodiscard]] std::string text(Symbol s) const {
        return s.valid() ? std::string(names_->str(s)) : std::string("_");
    }
    [[nodiscard]] std::string use_text(const UseItem& u) const {
        if (!u.braces) {
            return path(u.path);
        }
        return path(u.path) + ".{" + path(u.names, ", ") + "}";
    }
    [[nodiscard]] std::string path(std::span<const Ident> segments,
                                   std::string_view sep = ".") const {
        std::string out;
        for (const Ident& seg : segments) {
            out += (out.empty() ? "" : std::string(sep)) + text(seg.name);
        }
        return out;
    }

    // `T, const N`: a generic's parameters, its const ones marked (KEEL-125).
    [[nodiscard]] std::string generic_list(std::span<const Ident> ps,
                                           std::span<const ConstParam> consts) const {
        std::string out;
        for (std::size_t i = 0; i < ps.size(); ++i) {
            const bool is_const = std::any_of(consts.begin(), consts.end(),
                                              [&](const ConstParam& c) { return c.index == i; });
            out += (i == 0 ? "" : ", ") + std::string(is_const ? "const " : "") + text(ps[i].name);
        }
        return out;
    }

    void const_item(const ConstItem& c) {
        std::string what = c.is_pub ? "pub const" : "const";
        if (c.is_assert) {
            what = "const-assert";
        }
        emit(what, text(c.name.name), c.span);
        nest([&] {
            if (c.type != nullptr) {
                type(*c.type);
            }
            expr(*c.value);
        });
    }

    void item(const Item& it) {
        for (const Attr& a : it.attrs) { // `@export("x")` before the item it is on (W5)
            emit("attr", text(a.name.name), a.span);
            nest([&] {
                for (const Expr* e : a.args) {
                    expr(*e);
                }
            });
        }
        switch (it.kind) {
        case ItemKind::Error:
            emit("error-item", {}, it.span);
            return;
        case ItemKind::Use:
            emit("use", use_text(as<UseItem>(it)), it.span);
            return;
        case ItemKind::Const:
            const_item(as<ConstItem>(it));
            return;
        case ItemKind::Struct:
        case ItemKind::Enum:
        case ItemKind::Alias:
        case ItemKind::Impl:
        case ItemKind::Test:
        case ItemKind::Law:
        case ItemKind::Trait:
            w3_item(it);
            return;
        case ItemKind::Fn:
            break;
        }
        const auto& fn = as<FnItem>(it);
        const std::string mode =
            std::string(fn.is_spec ? "spec " : "") + (fn.is_lemma ? "lemma" : "fn");
        emit(std::string(it.is_pub ? "pub " : "") + (it.is_trusted ? "trusted " : "") +
                 (fn.is_extern ? "extern " + text(fn.abi) + " " : "") + mode,
             text(fn.name.name) + (fn.type_params.empty()
                                       ? ""
                                       : "<" + generic_list(fn.type_params, fn.const_params) + ">"),
             it.span);
        nest([&] {
            for (const Param& p : fn.params) {
                param(p);
            }
            if (fn.ret != nullptr) {
                emit("returns", {}, fn.ret->span);
                nest([&] { type(*fn.ret); });
            }
            for (const Contract& c : fn.contracts) {
                static constexpr std::array<std::string_view, 3> kNames = {"requires", "ensures",
                                                                           "decreases"};
                emit(kNames.at(static_cast<std::size_t>(c.kind)), {}, c.span);
                nest([&] { expr(*c.expr); });
            }
            if (fn.body == nullptr) { // a trait's method (KEEL-028)
                return;
            }
            emit(fn.expr_body ? "body =" : "body", {}, fn.body->span);
            nest([&] { expr(*fn.body); });
        });
    }

    void param(const Param& p) {
        static constexpr std::array<std::string_view, 4> kSelf = {"", "self", "&self", "&mut self"};
        if (p.self_kind != SelfKind::None) {
            emit("param", std::string(kSelf.at(static_cast<std::size_t>(p.self_kind))), p.span);
            return;
        }
        emit("param", text(p.name.name), p.span);
        nest([&] { type(*p.type); });
    }

    void struct_decl(const StructItem& st, const std::string& pub) {
        emit(pub + "struct", text(st.name.name), st.span);
        nest([&] {
            for (const Field& f : st.fields) {
                emit(f.is_pub ? "pub field" : "field", text(f.name.name), f.span);
                nest([&] { type(*f.type); });
            }
            if (st.invariant != nullptr) {
                emit("invariant", {}, st.invariant->span);
                nest([&] { expr(*st.invariant); });
            }
        });
    }

    void enum_decl(const EnumItem& en, const std::string& pub) {
        emit(pub + "enum", text(en.name.name), en.span);
        nest([&] {
            for (const Variant& v : en.variants) {
                emit("variant", text(v.name.name), v.span);
                nest([&] {
                    for (const Type* t : v.payload) {
                        type(*t);
                    }
                });
            }
        });
    }

    // `pub `, `trusted `, both or neither.
    static std::string prefix(const Item& it) {
        return std::string(it.is_pub ? "pub " : "") + (it.is_trusted ? "trusted " : "");
    }

    // Struct, Enum, Alias, Impl and Test (W3, KEEL-017), split out of item().
    void w3_item(const Item& it) {
        const std::string pub = prefix(it);
        if (it.kind == ItemKind::Struct) {
            struct_decl(as<StructItem>(it), pub);
        } else if (it.kind == ItemKind::Enum) {
            enum_decl(as<EnumItem>(it), pub);
        } else if (it.kind == ItemKind::Alias) {
            const auto& al = as<AliasItem>(it);
            emit(pub + "type", text(al.name.name), it.span);
            nest([&] {
                type(*al.type);
                if (al.where != nullptr) {
                    emit("where", {}, al.where->span);
                    nest([&] { expr(*al.where); });
                }
            });
        } else if (it.kind == ItemKind::Trait) {
            const auto& tr = as<TraitItem>(it);
            emit(pub + "trait", text(tr.name.name), it.span);
            nest([&] {
                for (const Item* member : tr.items) {
                    item(*member);
                }
            });
        } else if (it.kind == ItemKind::Law) {
            const auto& law = as<LawItem>(it);
            emit(pub + "law", text(law.name.name), it.span);
            nest([&] {
                for (const Param& p : law.params) {
                    param(p);
                }
                expr(*law.rule);
                if (law.proof != nullptr) {
                    emit("by", {}, law.proof->span);
                    nest([&] { expr(*law.proof); });
                }
            });
        } else if (it.kind == ItemKind::Impl) {
            const auto& im = as<ImplItem>(it);
            emit("impl",
                 (im.type_params.empty()
                      ? ""
                      : "<" + generic_list(im.type_params, im.const_params) + "> ") +
                     path(im.trait_path),
                 it.span);
            nest([&] {
                type(*im.type);
                for (const Item* inner : im.items) {
                    item(*inner);
                }
            });
        } else {
            const auto& te = as<TestItem>(it);
            emit("test", text(te.name), it.span);
            nest([&] { expr(*te.body); });
        }
    }

    void pattern(const Pattern& p) {
        switch (p.kind) {
        case PatternKind::Error:
            emit("error-pattern", {}, p.span);
            return;
        case PatternKind::Wildcard:
            emit("pattern", "_", p.span);
            return;
        case PatternKind::Literal:
            emit("pattern", "literal", p.span);
            nest([&] { expr(*as<LiteralPattern>(p).value); });
            return;
        case PatternKind::Binding:
            emit("pattern", text(as<BindingPattern>(p).name.name), p.span);
            return;
        case PatternKind::Path:
            emit("pattern", path(as<PathPattern>(p).path), p.span);
            return;
        case PatternKind::Tuple: {
            const auto& t = as<TuplePattern>(p);
            emit("pattern", path(t.path) + "()", p.span);
            nest([&] {
                for (const Pattern* e : t.elems) {
                    pattern(*e);
                }
            });
            return;
        }
        case PatternKind::Struct: {
            const auto& st = as<StructPattern>(p);
            emit("pattern", path(st.path) + "{}", p.span);
            nest([&] {
                for (const FieldPattern& f : st.fields) {
                    emit("field", text(f.name.name), f.span);
                    if (f.pattern != nullptr) {
                        nest([&] { pattern(*f.pattern); });
                    }
                }
            });
            return;
        }
        case PatternKind::Range: {
            const auto& r = as<RangePattern>(p);
            emit("pattern", r.inclusive ? "..=" : "..", p.span);
            nest([&] {
                expr(*r.lo);
                expr(*r.hi);
            });
            return;
        }
        }
    }

    void type(const Type& t) {
        switch (t.kind) {
        case TypeKind::Error:
            emit("error-type", {}, t.span);
            return;
        case TypeKind::Never:
            emit("type", "never", t.span);
            return;
        case TypeKind::Unit:
            emit("type", "()", t.span);
            return;
        case TypeKind::Ref: {
            const auto& r = as<RefType>(t);
            emit("type", r.is_mut ? "&mut" : "&", t.span);
            nest([&] { type(*r.inner); });
            return;
        }
        case TypeKind::Ptr: {
            const auto& r = as<PtrType>(t);
            emit("type", r.is_mut ? "*mut" : "*", t.span);
            nest([&] { type(*r.inner); });
            return;
        }
        case TypeKind::ConstArg: // `64` in `Buf<64>` (KEEL-125)
            emit("type", "const", t.span);
            nest([&] { expr(*as<ConstArgType>(t).value); });
            return;
        case TypeKind::Array: {
            const auto& a = as<ArrayType>(t);
            emit("type", "[;]", t.span);
            nest([&] {
                type(*a.elem);
                expr(*a.len);
            });
            return;
        }
        case TypeKind::Slice:
            emit("type", "[]", t.span);
            nest([&] { type(*as<SliceType>(t).elem); });
            return;
        case TypeKind::Named: {
            const auto& n = as<NamedType>(t);
            emit("type", path(n.path) + (n.args.empty() ? "" : "<>"), t.span);
            if (!n.args.empty()) {
                nest([&] {
                    for (const Type* a : n.args) {
                        type(*a);
                    }
                });
            }
            return;
        }
        }
    }

    void stmt(const Stmt& s) {
        switch (s.kind) {
        case StmtKind::Error:
            emit("error-stmt", {}, s.span);
            return;
        case StmtKind::Let: {
            const auto& let = as<LetStmt>(s);
            emit(let.is_ghost ? "ghost let" : "let", text(let.name.name), s.span);
            nest([&] {
                if (let.type != nullptr) {
                    type(*let.type);
                }
                expr(*let.init);
            });
            return;
        }
        case StmtKind::Reveal: {
            const auto& r = as<RevealStmt>(s);
            emit("reveal", path(r.path) + (r.fuel.valid() ? " fuel " + text(r.fuel) : ""), s.span);
            return;
        }
        case StmtKind::Var: {
            const auto& var = as<VarStmt>(s);
            emit("var", text(var.name.name), s.span);
            nest([&] {
                if (var.type != nullptr) {
                    type(*var.type);
                }
                expr(*var.init);
            });
            return;
        }
        case StmtKind::Assign: {
            const auto& a = as<AssignStmt>(s);
            emit("assign", std::string(spelling(a.op)), s.span);
            nest([&] {
                expr(*a.place);
                expr(*a.value);
            });
            return;
        }
        case StmtKind::Expr: {
            const auto& e = as<ExprStmt>(s);
            emit(e.semicolon ? "expr;" : "expr", {}, s.span);
            nest([&] { expr(*e.expr); });
            return;
        }
        case StmtKind::Return: {
            const auto& r = as<ReturnStmt>(s);
            emit("return", {}, s.span);
            if (r.value != nullptr) {
                nest([&] { expr(*r.value); });
            }
            return;
        }
        case StmtKind::While: {
            const auto& w = as<WhileStmt>(s);
            emit("while", {}, s.span);
            nest([&] {
                expr(*w.cond);
                clauses(w.clauses);
                expr(*w.body);
            });
            return;
        }
        case StmtKind::For: {
            const auto& f = as<ForStmt>(s);
            emit("for", text(f.var.name), s.span);
            nest([&] {
                expr(*f.range);
                clauses(f.clauses);
                expr(*f.body);
            });
            return;
        }
        case StmtKind::Break:
            emit("break", {}, s.span);
            return;
        case StmtKind::Continue:
            emit("continue", {}, s.span);
            return;
        case StmtKind::Assert:
            emit("assert", {}, s.span);
            nest([&] { expr(*as<AssertStmt>(s).cond); });
            return;
        case StmtKind::Assume:
            emit("assume", {}, s.span);
            nest([&] { expr(*as<AssumeStmt>(s).cond); });
            return;
        case StmtKind::Trusted:
            emit("trusted", {}, s.span);
            nest([&] { expr(*as<TrustedStmt>(s).body); });
            return;
        }
    }

    void clauses(std::span<const LoopClause> cs) {
        for (const LoopClause& c : cs) {
            emit(c.kind == LoopClauseKind::Invariant ? "invariant" : "decreases", {}, c.span);
            nest([&] { expr(*c.expr); });
        }
    }

    // Array, Repeat, Old and Quant (W2, KEEL-016), split out of expr() to keep it readable.
    void w2_expr(const Expr& e) {
        if (e.kind == ExprKind::Array) {
            emit("array", {}, e.span);
            nest([&] {
                for (const Expr* x : as<ArrayExpr>(e).elems) {
                    expr(*x);
                }
            });
        } else if (e.kind == ExprKind::Repeat) {
            emit("repeat", {}, e.span);
            nest([&] {
                expr(*as<RepeatExpr>(e).value);
                expr(*as<RepeatExpr>(e).count);
            });
        } else if (e.kind == ExprKind::Old) {
            emit("old", {}, e.span);
            nest([&] { expr(*as<OldExpr>(e).inner); });
        } else {
            quantifier(as<QuantExpr>(e));
        }
    }

    // StructLit and Match (W3, KEEL-017).
    void w3_expr(const Expr& e) {
        if (e.kind == ExprKind::StructLit) {
            const auto& sl = as<StructLitExpr>(e);
            emit("struct-lit", path(sl.path), e.span);
            nest([&] {
                for (const FieldInit& f : sl.fields) {
                    emit("field", text(f.name.name), f.span);
                    nest([&] { expr(*f.value); });
                }
            });
            return;
        }
        const auto& m = as<MatchExpr>(e);
        emit("match", {}, e.span);
        nest([&] {
            expr(*m.subject);
            for (const Arm& a : m.arms) {
                emit("arm", {}, a.span);
                nest([&] {
                    pattern(*a.pattern);
                    if (a.guard != nullptr) {
                        emit("guard", {}, a.guard->span);
                        nest([&] { expr(*a.guard); });
                    }
                    expr(*a.body);
                });
            }
        });
    }

    void quantifier(const QuantExpr& q) {
        emit(q.is_forall ? "forall" : "exists", q.range != nullptr ? text(q.var.name) : "(typed)",
             q.span);
        nest([&] {
            if (q.range != nullptr) {
                expr(*q.range);
            }
            for (const Param& p : q.typed) {
                emit("param", text(p.name.name), p.span);
                nest([&] { type(*p.type); });
            }
            if (q.trigger != nullptr) {
                emit("trigger", {}, q.trigger->span);
                nest([&] { expr(*q.trigger); });
            }
            expr(*q.body);
        });
    }

    void asm_expr(const AsmExpr& a) {
        emit("asm", a.tmpl.valid() ? text(a.tmpl) : std::string(), a.span);
        nest([&] {
            for (const AsmOperand& op : a.operands) {
                emit(std::string(spelling(op.dir)),
                     op.reg.valid() ? text(op.reg) : std::string("reg"), op.span);
                if (op.value != nullptr) {
                    nest([&] { expr(*op.value); });
                }
            }
        });
    }

    // callee, `type-args` if any (`f::<u32>(x)`, KEEL-027), then the arguments.
    void call(const CallExpr& c) {
        emit("call", {}, c.span);
        nest([&] {
            expr(*c.callee);
            if (!c.type_args.empty()) {
                emit("type-args", {},
                     Span{c.span.file, c.type_args.front()->span.lo, c.type_args.back()->span.hi});
                nest([&] {
                    for (const Type* t : c.type_args) {
                        type(*t);
                    }
                });
            }
            for (const Expr* arg : c.args) {
                expr(*arg);
            }
        });
    }

    void expr(const Expr& e) {
        switch (e.kind) {
        case ExprKind::Array:
        case ExprKind::Repeat:
        case ExprKind::Old:
        case ExprKind::Quant:
            w2_expr(e);
            return;
        case ExprKind::SelfValue:
            emit("self", {}, e.span);
            return;
        case ExprKind::Asm:
            asm_expr(as<AsmExpr>(e));
            return;
        case ExprKind::StructLit:
        case ExprKind::Match:
            w3_expr(e);
            return;
        case ExprKind::Error:
            emit("error-expr", {}, e.span);
            return;
        case ExprKind::Int:
            emit("int", text(as<LitExpr>(e).text), e.span);
            return;
        case ExprKind::Bool:
            emit("bool", as<LitExpr>(e).value ? "true" : "false", e.span);
            return;
        case ExprKind::Str:
            emit("str", text(as<LitExpr>(e).text), e.span);
            return;
        case ExprKind::Byte:
            emit("byte", text(as<LitExpr>(e).text), e.span);
            return;
        case ExprKind::Name:
            emit("name", text(as<NameExpr>(e).name), e.span);
            return;
        case ExprKind::Result:
            emit("result", {}, e.span);
            return;
        case ExprKind::Paren:
            emit("paren", {}, e.span);
            nest([&] { expr(*as<ParenExpr>(e).inner); });
            return;
        case ExprKind::Unary: {
            const auto& u = as<UnaryExpr>(e);
            emit("unary", std::string(spelling(u.op)), e.span);
            nest([&] { expr(*u.operand); });
            return;
        }
        case ExprKind::Cast: {
            const auto& c = as<CastExpr>(e);
            emit("cast", {}, e.span);
            nest([&] {
                expr(*c.value);
                type(*c.type);
            });
            return;
        }
        case ExprKind::Index: {
            const auto& i = as<IndexExpr>(e);
            emit("index", {}, e.span);
            nest([&] {
                expr(*i.base);
                expr(*i.index);
            });
            return;
        }
        case ExprKind::Try:
            emit("try", {}, e.span);
            nest([&] { expr(*as<TryExpr>(e).inner); });
            return;
        case ExprKind::Binary: {
            const auto& b = as<BinaryExpr>(e);
            emit("binary", std::string(spelling(b.op)), e.span);
            nest([&] {
                expr(*b.lhs);
                expr(*b.rhs);
            });
            return;
        }
        case ExprKind::Chain: {
            const auto& c = as<ChainExpr>(e);
            std::string ops;
            for (const BinOp op : c.ops) {
                ops += (ops.empty() ? "" : " ") + std::string(spelling(op));
            }
            emit("chain", ops, e.span);
            nest([&] {
                for (const Expr* operand : c.operands) {
                    expr(*operand);
                }
            });
            return;
        }
        case ExprKind::Call:
            call(as<CallExpr>(e));
            return;
        case ExprKind::Field: {
            const auto& f = as<FieldExpr>(e);
            emit("field", text(f.field.name), e.span);
            nest([&] { expr(*f.base); });
            return;
        }
        case ExprKind::If: {
            const auto& i = as<IfExpr>(e);
            emit("if", {}, e.span);
            nest([&] {
                expr(*i.cond);
                expr(*i.then);
                if (i.otherwise != nullptr) {
                    expr(*i.otherwise);
                }
            });
            return;
        }
        case ExprKind::Block: {
            const auto& b = as<BlockExpr>(e);
            emit("block", {}, e.span);
            nest([&] {
                for (const Stmt* s : b.stmts) {
                    stmt(*s);
                }
                if (b.tail != nullptr) {
                    emit("tail", {}, b.tail->span);
                    nest([&] { expr(*b.tail); });
                }
            });
            return;
        }
        }
    }

    const Interner* names_;
    NodeFn visit_;
    void* context_;
    std::size_t depth_ = 0;
};
// NOLINTEND(misc-no-recursion)

} // namespace

void walk(const Module& module, const Interner& names, NodeFn visit, void* context) {
    Walker(names, visit, context).module(module);
}

namespace {

// NOLINTBEGIN(misc-no-recursion): bounded by the parser's nesting limit (P0006)
std::string group(const Expr& e, const Interner& names);

std::string type_text(const Type& t, const Interner& names) {
    switch (t.kind) {
    case TypeKind::Error:
        return "<error>";
    case TypeKind::Never:
        return "never";
    case TypeKind::Unit:
        return "()";
    case TypeKind::Ref: {
        const auto& r = as<RefType>(t);
        return std::string(r.is_mut ? "&mut " : "&") + type_text(*r.inner, names);
    }
    case TypeKind::Ptr: {
        const auto& r = as<PtrType>(t);
        return std::string(r.is_mut ? "*mut " : "*") + type_text(*r.inner, names);
    }
    case TypeKind::Array:
        return "[" + type_text(*as<ArrayType>(t).elem, names) + "; " +
               group(*as<ArrayType>(t).len, names) + "]";
    case TypeKind::Slice:
        return "[" + type_text(*as<SliceType>(t).elem, names) + "]";
    case TypeKind::ConstArg:
        return group(*as<ConstArgType>(t).value, names);
    case TypeKind::Named:
        break;
    }
    std::string out;
    for (const Ident& seg : as<NamedType>(t).path) {
        out += (out.empty() ? "" : ".") + std::string(names.str(seg.name));
    }
    return out;
}

std::string group(const Expr& e, const Interner& names) {
    const auto text = [&](Symbol s) { return std::string(names.str(s)); };
    switch (e.kind) {
    case ExprKind::Error:
        return "<error>";
    case ExprKind::Int:
    case ExprKind::Str:
    case ExprKind::Byte:
        return text(as<LitExpr>(e).text);
    case ExprKind::Bool:
        return as<LitExpr>(e).value ? "true" : "false";
    case ExprKind::Name:
        return text(as<NameExpr>(e).name);
    case ExprKind::Result:
        return "result";
    case ExprKind::Paren:
        return group(*as<ParenExpr>(e).inner, names);
    case ExprKind::If:
        return "if…";
    case ExprKind::Block:
        return "{…}";
    case ExprKind::Asm:
        return "asm(…)";
    case ExprKind::Unary: {
        const auto& u = as<UnaryExpr>(e);
        const std::string op(spelling(u.op));
        return "(" + op + (u.op == UnOp::RefMut ? " " : "") + group(*u.operand, names) + ")";
    }
    case ExprKind::Cast: {
        const auto& c = as<CastExpr>(e);
        return "(" + group(*c.value, names) + " as " + type_text(*c.type, names) + ")";
    }
    case ExprKind::Binary: {
        const auto& b = as<BinaryExpr>(e);
        return "(" + group(*b.lhs, names) + " " + std::string(spelling(b.op)) + " " +
               group(*b.rhs, names) + ")";
    }
    case ExprKind::Chain: {
        const auto& c = as<ChainExpr>(e);
        std::string out = "(" + group(*c.operands[0], names);
        for (std::size_t i = 0; i < c.ops.size(); ++i) {
            out += " " + std::string(spelling(c.ops[i])) + " " + group(*c.operands[i + 1], names);
        }
        return out + ")";
    }
    case ExprKind::Call: {
        const auto& c = as<CallExpr>(e);
        std::string out = "(" + group(*c.callee, names) + "(";
        for (std::size_t i = 0; i < c.args.size(); ++i) {
            out += (i == 0 ? "" : ", ") + group(*c.args[i], names);
        }
        return out + "))";
    }
    case ExprKind::Field: {
        const auto& f = as<FieldExpr>(e);
        return "(" + group(*f.base, names) + "." + text(f.field.name) + ")";
    }
    case ExprKind::Index: {
        const auto& i = as<IndexExpr>(e);
        return "(" + group(*i.base, names) + "[" + group(*i.index, names) + "])";
    }
    case ExprKind::Try:
        return "(" + group(*as<TryExpr>(e).inner, names) + "?)";
    case ExprKind::Array: {
        std::string out = "[";
        for (const Expr* x : as<ArrayExpr>(e).elems) {
            out += (out.size() == 1 ? "" : ", ") + group(*x, names);
        }
        return out + "]";
    }
    case ExprKind::Repeat:
        return "[" + group(*as<RepeatExpr>(e).value, names) + "; " +
               group(*as<RepeatExpr>(e).count, names) + "]";
    case ExprKind::Old:
        return "old(" + group(*as<OldExpr>(e).inner, names) + ")";
    case ExprKind::SelfValue:
        return "self";
    case ExprKind::StructLit:
        return "{struct}";
    case ExprKind::Match:
        return "match…";
    case ExprKind::Quant: {
        const auto& q = as<QuantExpr>(e);
        return std::string("(") + (q.is_forall ? "forall " : "exists ") +
               (q.range != nullptr ? text(q.var.name) + " in " + group(*q.range, names) : "(…)") +
               ": " + group(*q.body, names) + ")";
    }
    }
    return "<?>";
}
// NOLINTEND(misc-no-recursion)

} // namespace

std::string parenthesize(const Expr& expr, const Interner& names) {
    return group(expr, names);
}

bool has_errors(const Item& item, const Interner& names) {
    if (item.kind == ItemKind::Error) {
        return true;
    }
    // Walk a one-item module, so the check sees exactly what walk() (and so --dump-ast) sees.
    const std::array<const Item*, 1> items{&item};
    const Module one{item.span.file, item.span, items};
    bool found = false;
    walk(one, names, [&](const NodeInfo& n) { found = found || n.kind.starts_with("error-"); });
    return found;
}

std::string dump(const Module& module, const SourceMap& sources, const Interner& names) {
    std::string out;
    walk(module, names, [&](const NodeInfo& n) {
        const LineCol from = sources.line_col(n.span.file, n.span.lo);
        const LineCol to = sources.line_col(n.span.file, n.span.hi);
        out.append(2 * n.depth, ' ');
        out += n.kind;
        if (!n.label.empty()) {
            out += ' ';
            out += n.label;
        }
        out += ' ' + std::to_string(from.line) + ":" + std::to_string(from.col) + "-" +
               std::to_string(to.line) + ":" + std::to_string(to.col) + '\n';
    });
    return out;
}

} // namespace keel::ast
