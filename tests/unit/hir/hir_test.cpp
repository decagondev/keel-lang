// Unit tests for the HIR validator (KEEL-023): each rule rejects a hand-built bad tree, and a good
// tree passes. The validator must not trust whoever built the HIR.
#include "keel/hir.h"

#include <doctest/doctest.h>

#include <string>
#include <vector>

namespace {

using namespace keel::hir;

// fn f(a: u8) -> u8 = <body>, where make_body builds the body in m.
struct Fixture {
    Module m;
    TypeId u8, u32, boolean;
    LocalId a;
    Fixture() {
        u8 = m.types.integer(IntKind::U8);
        u32 = m.types.integer(IntKind::U32);
        boolean = m.types.boolean();
        Local l;
        l.type = u8;
        a = m.local(l);
    }
    Expr& read_a(Mode mode = Mode::Exec) {
        Expr& e = m.expr(ExprKind::Local, u8, mode, {});
        e.local = a;
        return e;
    }
    Expr& lit(TypeId t, std::uint64_t v, bool negative = false) {
        Expr& e = m.expr(ExprKind::Int, t, Mode::Exec, {});
        e.value = v;
        e.negative = negative;
        return e;
    }
    std::vector<std::string> check(const Expr& body, TypeId ret) {
        Function f;
        f.def = keel::DefId(0);
        f.params = {a};
        f.ret = ret;
        f.body = &body;
        m.functions.push_back(f);
        return validate(m);
    }
};

bool mentions(const std::vector<std::string>& problems, const std::string& what) {
    for (const auto& p : problems) {
        if (p.find(what) != std::string::npos) {
            return true;
        }
    }
    return false;
}

} // namespace

TEST_CASE("a well-typed tree is valid") {
    Fixture x;
    Expr& add = x.m.expr(ExprKind::Binary, x.u8, Mode::Exec, {});
    add.binop = keel::ast::BinOp::Add;
    add.kids = {&x.read_a(), &x.lit(x.u8, 1)};
    CHECK(x.check(add, x.u8).empty());
}

TEST_CASE("the validator rejects each kind of bad tree") {
    SUBCASE("operand types differ") {
        Fixture x;
        Expr& add = x.m.expr(ExprKind::Binary, x.u8, Mode::Exec, {});
        add.binop = keel::ast::BinOp::Add;
        add.kids = {&x.read_a(), &x.lit(x.u32, 1)};
        CHECK(mentions(x.check(add, x.u8), "arithmetic on u8 and u32"));
    }
    SUBCASE("a literal that does not fit") {
        Fixture x;
        CHECK(mentions(x.check(x.lit(x.u8, 256), x.u8), "does not fit u8"));
    }
    SUBCASE("the body's type is not the return type") {
        Fixture x;
        CHECK(mentions(x.check(x.read_a(), x.u32), "the body is u8, not u32"));
    }
    SUBCASE("a local read at another type") {
        Fixture x;
        Expr& e = x.m.expr(ExprKind::Local, x.u32, Mode::Exec, {});
        e.local = x.a;
        CHECK(mentions(x.check(e, x.u32), "declared u8"));
    }
    SUBCASE("a spec expression in compiled code") {
        Fixture x;
        CHECK(mentions(x.check(x.read_a(Mode::Spec), x.u8), "spec expression in compiled code"));
    }
    SUBCASE("an error type") {
        Fixture x;
        Expr& e = x.m.expr(ExprKind::Bool, x.m.types.error(), Mode::Exec, {});
        CHECK(mentions(x.check(e, x.boolean), "no type, or an error type"));
    }
    SUBCASE("a condition that is not a bool") {
        Fixture x;
        Expr& i = x.m.expr(ExprKind::If, x.u8, Mode::Exec, {});
        i.kids = {&x.read_a(), &x.read_a(), &x.read_a()};
        CHECK(mentions(x.check(i, x.u8), "a condition is u8, not bool"));
    }
    SUBCASE("a call with the wrong arguments") {
        Fixture x;
        Expr& callee = x.m.expr(ExprKind::Item, x.m.types.fn({x.u32}, x.u8), Mode::Exec, {});
        callee.def = keel::DefId(1);
        Expr& call = x.m.expr(ExprKind::Call, x.u8, Mode::Exec, {});
        call.kids = {&callee, &x.read_a()};
        CHECK(mentions(x.check(call, x.u8), "an argument is u8, not u32"));
        call.kids = {&callee};
        CHECK(mentions(validate(x.m), "wrong number of arguments"));
    }
    SUBCASE("an asm output that cannot be assigned (KEEL-082)") {
        Fixture x;
        Expr& a = x.m.expr(ExprKind::Asm, x.m.types.unit(), Mode::Exec, {});
        a.asm_ops = {AsmOperand{.dir = keel::ast::AsmDir::Out, .reg = {}}};
        a.kids = {&x.read_a()}; // `a` is a parameter, not a var
        Expr& body = x.m.expr(ExprKind::Block, x.u8, Mode::Exec, {});
        Stmt& s = x.m.stmt(StmtKind::Expr, {});
        s.value = &a;
        body.stmts = {&s};
        body.kids = {&x.read_a()};
        CHECK(mentions(x.check(body, x.u8), "an asm output that cannot be assigned"));
    }
    SUBCASE("an asm with a value missing (KEEL-082)") {
        Fixture x;
        Expr& a = x.m.expr(ExprKind::Asm, x.m.types.unit(), Mode::Exec, {});
        a.asm_ops = {AsmOperand{.dir = keel::ast::AsmDir::In, .reg = "eax"}};
        Expr& body = x.m.expr(ExprKind::Block, x.u8, Mode::Exec, {});
        Stmt& s = x.m.stmt(StmtKind::Expr, {});
        s.value = &a;
        body.stmts = {&s};
        body.kids = {&x.read_a()};
        CHECK(mentions(x.check(body, x.u8), "one value for each operand"));
    }
    SUBCASE("an assignment to a let") {
        Fixture x;
        Stmt& s = x.m.stmt(StmtKind::Assign, {});
        s.place = &x.read_a();
        s.value = &x.lit(x.u8, 1);
        Expr& b = x.m.expr(ExprKind::Block, x.m.types.unit(), Mode::Exec, {});
        b.stmts = {&s};
        CHECK(mentions(x.check(b, x.m.types.unit()), "not a var"));
    }
    SUBCASE("a ghost statement that is not a call") {
        Fixture x;
        Stmt& s = x.m.stmt(StmtKind::Expr, {});
        s.mode = Mode::Ghost;
        s.value = &x.read_a();
        Expr& b = x.m.expr(ExprKind::Block, x.m.types.unit(), Mode::Exec, {});
        b.stmts = {&s};
        CHECK(mentions(x.check(b, x.m.types.unit()), "ghost statement that is not a call"));
    }
}

TEST_CASE("opaque nodes are valid, and counted") {
    Fixture x;
    Expr& o = x.m.expr(ExprKind::Opaque, x.m.types.opaque(), Mode::Exec, {});
    Function f;
    f.def = keel::DefId(0);
    f.ret = x.m.types.opaque();
    f.body = &o;
    x.m.functions.push_back(f);
    std::size_t opaque = 0;
    CHECK(validate(x.m, &opaque).empty());
    CHECK(opaque == 1);
}

// KEEL-024: each new rule rejects its bad tree, and the same tree made right passes.
TEST_CASE("the validator checks arrays, slices, references, ranges and loop steps") {
    using keel::ast::BinOp;
    using keel::ast::UnOp;
    SUBCASE("an element of the wrong type") {
        Fixture x;
        const TypeId usize = x.m.types.integer(IntKind::Usize);
        const TypeId arr = x.m.types.array(x.u8, 2);
        Expr& base = x.m.expr(ExprKind::Array, arr, Mode::Exec, {});
        base.kids = {&x.lit(x.u8, 1), &x.lit(x.u8, 2)};
        Expr& ix = x.m.expr(ExprKind::Index, x.u8, Mode::Exec, {});
        ix.kids = {&base, &x.lit(usize, 0)};
        CHECK(x.check(ix, x.u8).empty());
        ix.type = x.u32;
        CHECK(mentions(validate(x.m), "an element typed u32, not u8"));
    }
    SUBCASE("an index that is not a usize") {
        Fixture x;
        const TypeId arr = x.m.types.array(x.u8, 1);
        Expr& base = x.m.expr(ExprKind::Array, arr, Mode::Exec, {});
        base.kids = {&x.lit(x.u8, 1)};
        Expr& ix = x.m.expr(ExprKind::Index, x.u8, Mode::Exec, {});
        ix.kids = {&base, &x.lit(x.u32, 0)};
        CHECK(mentions(x.check(ix, x.u8), "an index of type u32"));
    }
    SUBCASE("an array literal whose length is not its element count") {
        Fixture x;
        Expr& a = x.m.expr(ExprKind::Array, x.m.types.array(x.u8, 2), Mode::Exec, {});
        a.kids = {&x.lit(x.u8, 1), &x.lit(x.u8, 2)};
        CHECK(x.check(a, x.m.types.array(x.u8, 2)).empty());
        a.kids = {&x.lit(x.u8, 1)};
        CHECK(mentions(validate(x.m), "an array of 1 elements typed [u8; 2]"));
    }
    SUBCASE("a repeat whose count is not its length") {
        Fixture x;
        Expr& r = x.m.expr(ExprKind::Repeat, x.m.types.array(x.u8, 3), Mode::Exec, {});
        r.kids = {&x.lit(x.u8, 0)};
        r.value = 3;
        CHECK(x.check(r, x.m.types.array(x.u8, 3)).empty());
        r.value = 4;
        CHECK(mentions(validate(x.m), "a repeat of 4 typed [u8; 3]"));
    }
    SUBCASE("a reference typed as something else") {
        Fixture x;
        Expr& r = x.m.expr(ExprKind::Unary, x.m.types.ref(x.u8, false), Mode::Exec, {});
        r.unop = UnOp::Ref;
        r.kids = {&x.read_a()};
        CHECK(x.check(r, x.m.types.ref(x.u8, false)).empty());
        r.type = x.m.types.ref(x.u8, true); // `&a` typed `&mut u8`
        x.m.functions.back().ret = r.type;
        CHECK(mentions(validate(x.m), "a reference typed &mut u8 to u8"));
    }
    SUBCASE("a range typed as something else") {
        Fixture x;
        Expr& r = x.m.expr(ExprKind::Binary, x.m.types.range(x.u8), Mode::Exec, {});
        r.binop = BinOp::Range;
        r.kids = {&x.lit(x.u8, 0), &x.read_a()};
        CHECK(x.check(r, x.m.types.range(x.u8)).empty());
        r.type = x.u8;
        x.m.functions.back().ret = x.u8;
        CHECK(mentions(validate(x.m), "a range of u8 and u8 typed u8"));
    }
    SUBCASE("a bad loop step is found") {
        Fixture x;
        Stmt& step = x.m.stmt(StmtKind::Assign, {});
        step.place = &x.read_a(); // a is a let: the step may not assign it
        step.value = &x.lit(x.u8, 1);
        Stmt& loop = x.m.stmt(StmtKind::While, {});
        const Expr& no = x.m.expr(ExprKind::Bool, x.boolean, Mode::Exec, {});
        loop.value = &no;
        const Expr& body = x.m.expr(ExprKind::Block, x.m.types.unit(), Mode::Exec, {});
        loop.body = &body;
        loop.step = &step;
        Expr& b = x.m.expr(ExprKind::Block, x.m.types.unit(), Mode::Exec, {});
        b.stmts = {&loop};
        CHECK(mentions(x.check(b, x.m.types.unit()), "not a var"));
    }
    SUBCASE("an assignment through a shared reference") {
        Fixture x;
        const TypeId usize = x.m.types.integer(IntKind::Usize);
        Local l;
        l.type = x.m.types.ref(x.m.types.slice(x.u8), true);
        const LocalId s = x.m.local(l);
        Expr& base = x.m.expr(ExprKind::Local, l.type, Mode::Exec, {});
        base.local = s;
        Expr& ix = x.m.expr(ExprKind::Index, x.u8, Mode::Exec, {});
        ix.kids = {&base, &x.lit(usize, 0)};
        Stmt& set = x.m.stmt(StmtKind::Assign, {});
        set.place = &ix;
        set.value = &x.lit(x.u8, 1);
        Expr& b = x.m.expr(ExprKind::Block, x.m.types.unit(), Mode::Exec, {});
        b.stmts = {&set};
        CHECK(x.check(b, x.m.types.unit()).empty()); // through &mut [u8]: fine
        x.m.locals.back().type = x.m.types.ref(x.m.types.slice(x.u8), false);
        base.type = x.m.locals.back().type;
        CHECK(mentions(validate(x.m), "not a var"));
    }
}

// KEEL-026: an Option<u8>-like enum and a two-field struct, described in the module's ADTs.
namespace {
struct Data : Fixture {
    keel::DefId opt{10}, some{11}, none{12}, pair{20}, fa{21}, fb{22};
    TypeId option_u8, pair_t;
    Data() {
        Adt o;
        o.def = opt;
        o.is_enum = true;
        o.generics = 1;
        o.variants = {{keel::Symbol{}, some, {m.types.param(0, "T")}, {}},
                      {keel::Symbol{}, none, {}, {}}};
        m.adts[opt] = o;
        option_u8 = m.types.adt(opt, "Option", {u8});
        Adt p;
        p.def = pair;
        p.fields = {{keel::Symbol{}, fa, u8, false, {}, {}},
                    {keel::Symbol{}, fb, boolean, false, {}, {}}};
        m.adts[pair] = p;
        pair_t = m.types.adt(pair, "Pair", {});
    }
    Expr& variant(keel::DefId v, std::size_t index, std::vector<const Expr*> kids) {
        Expr& e = m.expr(ExprKind::Variant, option_u8, Mode::Exec, {});
        e.def = v;
        e.value = index;
        e.kids = std::move(kids);
        return e;
    }
};
} // namespace

TEST_CASE("the validator checks structs, variants, fields and matches against the ADTs") {
    SUBCASE("a variant's payload has the instance's type") {
        Data x;
        Expr& ok = x.variant(x.some, 0, {&x.lit(x.u8, 1)});
        CHECK(x.check(ok, x.option_u8).empty());
        ok.kids = {&x.lit(x.u32, 1)}; // Some(1u32) as an Option<u8>
        CHECK(mentions(validate(x.m), "a part typed u32 where the type wants T"));
    }
    SUBCASE("a variant with the wrong payload count, or of another enum") {
        Data x;
        Expr& v = x.variant(x.none, 1, {&x.lit(x.u8, 1)});
        CHECK(mentions(x.check(v, x.option_u8), "a variant that its enum does not have"));
        v.kids.clear();
        v.def = x.some; // index 1 is None, not Some
        CHECK(mentions(validate(x.m), "a variant that its enum does not have"));
    }
    SUBCASE("a struct literal gives each field once, each of its type") {
        Data x;
        Expr& s = x.m.expr(ExprKind::StructLit, x.pair_t, Mode::Exec, {});
        s.def = x.pair;
        Expr& t = x.m.expr(ExprKind::Bool, x.boolean, Mode::Exec, {});
        t.value = 1;
        s.kids = {&x.lit(x.u8, 1), &t};
        CHECK(x.check(s, x.pair_t).empty());
        s.kids = {&t, &x.lit(x.u8, 1)}; // in the wrong order
        CHECK(mentions(validate(x.m), "a part typed bool where the type wants u8"));
        s.kids = {&x.lit(x.u8, 1)};
        CHECK(mentions(validate(x.m), "does not give each field once"));
    }
    SUBCASE("a field is one its struct has, read as its type") {
        Data x;
        Expr& s = x.m.expr(ExprKind::StructLit, x.pair_t, Mode::Exec, {});
        s.def = x.pair;
        Expr& t = x.m.expr(ExprKind::Bool, x.boolean, Mode::Exec, {});
        s.kids = {&x.lit(x.u8, 1), &t};
        Expr& f = x.m.expr(ExprKind::Field, x.u8, Mode::Exec, {});
        f.kids = {&s};
        f.value = 0;
        f.def = x.fa;
        CHECK(x.check(f, x.u8).empty());
        f.value = 2;
        CHECK(mentions(validate(x.m), "that its struct does not have"));
        f.value = 1;
        f.def = x.fb; // field b, a bool, read as u8
        CHECK(mentions(validate(x.m), "a field read as u8 but declared bool"));
    }
    SUBCASE("a match's patterns fit its subject, and its arms its type") {
        Data x;
        Expr& subject = x.variant(x.none, 1, {});
        Expr& m = x.m.expr(ExprKind::Match, x.u8, Mode::Exec, {});
        m.kids = {&subject};
        Pattern& some = x.m.pattern(PatternKind::Variant, x.option_u8, {});
        some.def = x.some;
        some.index = 0;
        some.kids = {&x.m.pattern(PatternKind::Wildcard, x.u8, {})};
        m.arms = {Arm{&some, nullptr, &x.lit(x.u8, 1), {}},
                  Arm{&x.m.pattern(PatternKind::Wildcard, x.option_u8, {}),
                      nullptr,
                      &x.lit(x.u8, 0),
                      {}}};
        CHECK(x.check(m, x.u8).empty());
        some.kids = {&x.m.pattern(PatternKind::Wildcard, x.u32, {})}; // Some(_: u32)
        CHECK(mentions(validate(x.m), "a sub-pattern typed u32"));
        some.kids = {};
        CHECK(mentions(validate(x.m), "does not fit Option<u8>"));
        some.kids = {&x.m.pattern(PatternKind::Wildcard, x.u8, {})};
        m.arms[1].body = &x.lit(x.u32, 0);
        CHECK(mentions(validate(x.m), "an arm is u32, not u8"));
    }
    SUBCASE("a field may be assigned in a var, or through &mut") {
        Data x;
        Local l;
        l.type = x.pair_t;
        const LocalId p = x.m.local(l); // a `let`
        Expr& read = x.m.expr(ExprKind::Local, x.pair_t, Mode::Exec, {});
        read.local = p;
        Expr& f = x.m.expr(ExprKind::Field, x.u8, Mode::Exec, {});
        f.kids = {&read};
        f.def = x.fa;
        Stmt& s = x.m.stmt(StmtKind::Assign, {});
        s.place = &f;
        s.value = &x.lit(x.u8, 2);
        Expr& body = x.m.expr(ExprKind::Block, x.m.types.unit(), Mode::Exec, {});
        body.stmts = {&s};
        CHECK(mentions(x.check(body, x.m.types.unit()), "an assignment to something that is not"));
        x.m.locals[p.raw()].is_mut = true;
        CHECK(validate(x.m).empty());
    }
}

TEST_CASE("split_asm: {n} and {} name operands, {{ and }} are braces (KEEL-082)") {
    using keel::hir::AsmPiece;
    std::vector<AsmPiece> p;
    CHECK_FALSE(keel::hir::split_asm("addq {1}, {0}", 2, p).has_value());
    REQUIRE(p.size() == 4);
    CHECK(p[0].text == "addq ");
    CHECK(p[1].operand == 1);
    CHECK(p[2].text == ", ");
    CHECK(p[3].operand == 0);
    CHECK_FALSE(keel::hir::split_asm("{} {} {0} {}", 2, p).has_value()); // {} follows the last
    REQUIRE(p.size() == 7);
    CHECK(p[0].operand == 0);
    CHECK(p[2].operand == 1);
    CHECK(p[4].operand == 0);
    CHECK(p[6].operand == 1);
    CHECK_FALSE(keel::hir::split_asm("x {{y}} %al", 0, p).has_value());
    REQUIRE(p.size() == 1);
    CHECK(p[0].text == "x {y} %al");
    CHECK(keel::hir::split_asm("{2}", 2, p).value_or("").find("names operand 2") !=
          std::string::npos);
    CHECK(keel::hir::split_asm("{a}", 1, p).value_or("").find("`{a}`") != std::string::npos);
    CHECK(keel::hir::split_asm("{0", 1, p).value_or("").find("unclosed") != std::string::npos);
    CHECK(keel::hir::split_asm("}", 0, p).value_or("").find("lone") != std::string::npos);
    CHECK(keel::hir::string_bytes("\"a\\n\\x41\"") == "a\nA");
}

TEST_CASE("lengths as types: Const, array_of, substitute, substituted and close_instances "
          "(KEEL-125)") {
    Module m;
    TypeTable& t = m.types;
    const TypeId u8 = t.integer(IntKind::U8);
    const TypeId n = t.param(0, "N");
    // an array's length is its params[1]: a Const of the length, the same type either way
    CHECK(t.array(u8, 4) == t.array_of(u8, t.constant(4)));
    CHECK(t[t.array(u8, 4)].len == 4);
    CHECK(t.name(t.array(u8, 4)) == "[u8; 4]");
    const TypeId generic = t.array_of(u8, n);
    CHECK(t[generic].len == 0);
    CHECK(t.name(generic) == "[u8; N]");
    CHECK(t.name(t.constant(64)) == "64");
    // substituting the length gives the array of that length, its len set
    CHECK(t.substitute(generic, {t.constant(7)}) == t.array(u8, 7));
    CHECK(t[t.substitute(generic, {t.constant(7)})].len == 7);
    // a Param's name is part of it, for messages; its index is what substitution reads
    CHECK(t.param(0, "N") != t.param(0, "T"));
    CHECK(t.substitute(t.param(0, "T"), {u8}) == u8);
    // substituted finds what the table holds and never adds
    const TypeId n99 = t.constant(99);
    const std::size_t before = t.size();
    CHECK(t.substituted(generic, {n99}) == generic);
    CHECK(t.size() == before);
    CHECK(t.substituted(generic, {t.constant(7)}) == t.array(u8, 7));
    // close_instances interns each instance's field types, so substituted finds them
    const keel::DefId buf(3);
    Adt a;
    a.def = buf;
    a.generics = 1;
    AdtField data;
    data.type = t.array_of(u8, n);
    a.fields.push_back(data);
    m.adts.emplace(buf, a);
    const TypeId c32 = t.constant(32);
    (void)t.adt(buf, "Buf", {c32});
    CHECK(t.substituted(generic, {c32}) == generic); // not yet held
    const std::size_t before_close = t.size();
    close_instances(m); // interns [u8; 32]: nothing above has
    CHECK(t.size() == before_close + 1);
    const TypeId found = t.substituted(generic, {c32});
    CHECK(found != generic);
    CHECK(t[found].kind == TypeKind::Array);
    CHECK(t[found].len == 32);
}
