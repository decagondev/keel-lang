// Unit tests for the C backend (KEEL-053): names, literals, strings, statement order, and what
// it refuses. Full programs are compiled and run by tests/run/ (the differential matrix).
#include "keel/cgen.h"
#include "keel/erase.h"
#include "keel/lex.h"
#include "keel/parse.h"
#include "keel/resolve.h"
#include "keel/types.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <memory>
#include <optional>
#include <string>

namespace {

struct Emitted {
    keel::SourceMap sm;
    keel::Interner names;
    keel::CollectingSink sink;
    keel::Arena arena;
    keel::cgen::Output out;
};

std::unique_ptr<Emitted> emit(const std::string& src, bool paranoid = false,
                              const std::optional<std::string>& tests = std::nullopt) {
    auto p = std::make_unique<Emitted>();
    const keel::FileId f = p->sm.add("m.kl", src);
    const auto tokens = keel::lex::lex(f, p->sm.text(f), p->names, p->sink);
    const auto& m = keel::parse::parse(f, tokens, p->names, p->arena, p->sink);
    const auto r = keel::resolve::resolve(m, p->names, p->sink);
    auto t = keel::types::check(m, r, p->names, p->sink);
    REQUIRE(p->sink.reported().empty());
    const keel::hir::Module exec = keel::erase::erase(
        keel::types::lower(m, r, p->names, t), {.paranoid = paranoid, .tests = tests.has_value()});
    p->out = keel::cgen::emit_c(
        exec, p->names, p->sm,
        {.module = "m", .source_path = "m.kl", .paranoid = paranoid, .tests = tests});
    return p;
}

bool has(const std::string& c, const std::string& part) {
    return c.find(part) != std::string::npos;
}

} // namespace

TEST_CASE("names: keel_<module>_<fn>, locals with their id, any Keel name made a C identifier") {
    CHECK(keel::cgen::c_identifier("ring-buf") == "ring_buf");
    CHECK(keel::cgen::c_identifier("9lives") == "_9lives");
    const auto p = emit("fn int(char: u8) -> u8 = char\n");
    CHECK(has(p->out.c, "uint8_t keel_m_int(uint8_t char_0)")); // C keywords stay apart
    CHECK(!p->out.has_main);
}

TEST_CASE("main: keel_program_main calls it, only fn main() with no parameters returning ()") {
    CHECK(emit("fn main() {}\n")->out.has_main);
    CHECK(has(emit("fn main() {}\n")->out.c,
              "void keel_program_main(void) {\n    keel_m_main();\n}"));
    CHECK(!emit("fn main(x: u8) {}\n")->out.has_main);
    CHECK(!emit("fn main() -> u8 = 0\n")->out.has_main);
}

TEST_CASE("literals: in their type, and the most negative value without overflowing a literal") {
    const auto p = emit("fn a() -> i64 = i64.MIN\nfn b() -> u64 = u64.MAX\nfn c() -> i8 = -5\n");
    CHECK(has(p->out.c, "return ((int64_t)INT64_MIN);"));
    CHECK(has(p->out.c, "return ((uint64_t)UINT64_C(18446744073709551615));"));
    CHECK(has(p->out.c, "return ((int8_t)-INT64_C(5));"));
}

TEST_CASE("strings: escapes decoded, then every byte that is not plain ASCII as octal") {
    const auto p =
        emit("use std.io\nfn main() {\n    io.println(\"a\\\"b\\\\c\\n\\u{E9}\\0?\")\n}\n");
    CHECK(has(p->out.c,
              "keel_std_io_println(KEEL_STR(\"a\\042b\\134c\\012\\303\\251\\000\\077\"));"));
}

TEST_CASE("order: calls are statements, in Keel's order, and && guards its right side") {
    const auto p = emit("fn f(x: u32) -> u32\n    ensures result == x\n= x\n"
                        "fn g() -> u32 = f(1) + f(2)\n"
                        "fn h(b: bool) -> bool = b && f(3) == 3\n");
    const std::string& c = p->out.c;
    const auto first = c.find("= keel_m_f(((uint32_t)1));");
    const auto second = c.find("= keel_m_f(((uint32_t)2));");
    REQUIRE(first != std::string::npos);
    REQUIRE(second != std::string::npos);
    CHECK(first < second);
    CHECK(has(c, "bool tmp_"));
    CHECK(has(c, "if (tmp_")); // f(3) runs only when b
}

TEST_CASE("wrapping operators and shifts go through uint64_t, proven operators are plain C") {
    const auto p = emit("fn w(a: i8, b: i8) -> i8 = a +% b\n"
                        "fn s(a: u32, n: u32) -> u32\n    requires n < 32\n= a << n\n"
                        "fn plain(a: u8, b: u8) -> u8\n    requires a + b <= 255\n= a + b\n");
    CHECK(has(p->out.c, "((int8_t)((uint64_t)a_0 + (uint64_t)b_1))"));
    CHECK(has(p->out.c, "((uint32_t)((uint64_t)a_2 << (uint64_t)n_3))"));
    CHECK(has(p->out.c, "((uint8_t)(a_4 + b_5))"));
}

TEST_CASE("linkage: static (KEEL_FN) unless C outside the file may call it (KEEL-061)") {
    const auto p = emit("fn f() -> u8 = 1\n"
                        "@export(\"g\")\nfn g() -> u8 = f()\n"
                        "@naked\ntrusted fn spin() {\n    asm(\"1: pause\")\n}\n"
                        "@section(\".boot\")\nfn early() {}\n"
                        "fn main() {}\n");
    CHECK(has(p->out.c, "\nKEEL_FN uint8_t keel_m_f(void);\n"));
    CHECK(has(p->out.c, "\nKEEL_FN uint8_t keel_m_g(void);\nuint8_t g(void);\n")); // the wrapper
    CHECK(has(p->out.c, "\n__attribute__((naked)) void keel_m_spin(void);\n"));
    CHECK(has(p->out.c, "\n__attribute__((section(\".boot\"))) void keel_m_early(void);\n"));
    CHECK(has(p->out.c, "\nKEEL_FN void keel_m_main(void);\n"));
    CHECK(has(p->out.c, "\nvoid keel_program_main(void) {\n")); // keel_rt.c calls it
}

TEST_CASE("#line names the .kl file and line before each statement") {
    const auto p = emit("fn f() -> u8 {\n    let x: u8 = 1\n    x\n}\n");
    CHECK(has(p->out.c, "#line 1 \"m.kl\"\nKEEL_FN uint8_t keel_m_f(void) {"));
    CHECK(has(p->out.c, "#line 2 \"m.kl\"\n    uint8_t x_0 = ((uint8_t)1);"));
    CHECK(has(p->out.c, "#line 3 \"m.kl\"\n    return x_0;"));
}

TEST_CASE("match: an if-chain on a copy of the subject, each arm ending in a goto (KEEL-057)") {
    const auto p = emit("fn f(x: u8) -> u8 = match x { 0 => 1, _ => 2 }\n");
    CHECK(p->out.problems.empty());
    CHECK(has(p->out.c, "    uint8_t tmp_1 = x_0;\n"));
    CHECK(has(p->out.c, "    if (tmp_1 == ((uint8_t)0)) {\n        tmp_0 = ((uint8_t)1);\n"
                        "        goto keel_match_2;\n    }\n"));
    // The unguarded last arm is the default, untested; nothing falls past it (BUG-0070). Only a
    // guarded last arm keeps keel_unreachable(), and that arm is always W0004: never reached.
    CHECK(has(p->out.c, "    }\n    {\n        tmp_0 = ((uint8_t)2);\n        goto keel_match_2;\n"
                        "    }\n    keel_match_2:;\n    return tmp_0;"));
    CHECK(!has(p->out.c, "keel_unreachable();"));
}

TEST_CASE("match: a subject behind a reference is read through it, unless an arm has a guard") {
    // BUG-0070. With no guard, the program runs no code between the first test and the last
    // binding, so reading through the reference sees what a copy would hold.
    const auto p =
        emit("enum S { A, B(u8) }\nfn r(s: &S) -> u8 = match *s { A => 0, B(k) => k }\n"
             "fn w(s: &mut S) -> u8 = match *s { A => 0, B(k) => k }\n"
             "fn q(s: &S, b: bool) -> u8 = match *s { A if b => 0, A => 1, B(k) => k }\n");
    CHECK(p->out.problems.empty());
    // &S: the reference is held, and the payload read through it in its own arm.
    CHECK(has(p->out.c, "    keel_m_S* tmp_1 = s_0;\n"));
    CHECK(has(p->out.c, "    if ((*tmp_1).tag == 0u) {\n"));
    CHECK(has(p->out.c, "        uint8_t k_1 = (*tmp_1).as.B._0;\n"));
    // &mut S: the same. An arm may write the place, but only in its body, after its bindings.
    CHECK(has(p->out.c, "    keel_m_S* tmp_4 = s_2;\n"));
    CHECK(has(p->out.c, "        uint8_t k_3 = (*tmp_4).as.B._0;\n"));
    // A guard is the program's code, run between tests: the subject is copied first.
    CHECK(has(p->out.c, "    keel_m_S tmp_7 = (*s_4);\n"));
}

TEST_CASE("unit payloads and empty structs: no member, since C has no empty struct (KEEL-057)") {
    const auto p = emit("struct E {}\nfn e() -> E = E {}\n"
                        "fn nothing() {}\nfn ok() -> Result<(), u8> = Ok(nothing())\n"
                        "fn g(r: Result<(), u8>) -> u8 = match r { Ok(_) => 0, Err(x) => x }\n");
    CHECK(p->out.problems.empty());
    CHECK(has(p->out.c, "typedef struct keel_m_E {\n    uint8_t unused;\n} keel_m_E;"));
    CHECK(has(p->out.c, "return ((keel_m_E){0});"));
    CHECK(has(p->out.c, "        struct { uint8_t _0; } Err;\n    } as;"));
    CHECK(!has(p->out.c, "} Ok;"));
    CHECK(has(p->out.c, "return ((keel_m_Result_unit_u8){.tag = 0u});"));
}

TEST_CASE("while: an endless C loop with the condition's statements before its test, each time") {
    const auto p = emit("fn g(i: u32) -> bool = i < 3\n"
                        "fn f() {\n    var i: u32 = 0\n    while g(i)\n        decreases 3 - i\n"
                        "    {\n        i = i + 1\n    }\n}\n");
    CHECK(p->out.problems.empty());
    CHECK(has(p->out.c, "#line 4 \"m.kl\"\n    for (;;) {\n        bool tmp_0 = keel_m_g(i_1);\n"
                        "        if (!(tmp_0)) {\n            break;\n        }\n"));
}

TEST_CASE("for: continue runs the step first, and an inclusive range stops before its step") {
    const auto p = emit("fn f() {\n    for i in 0..=255u8 {\n        if i == 3 { continue }\n"
                        "    }\n}\n");
    CHECK(p->out.problems.empty());
    const std::string& c = p->out.c;
    // At `continue`: the step (stop at the end, else i + 1), then `continue;`. The same step
    // follows the body.
    const std::string step =
        "{\n                    if (i_2 == t_1) {\n                        break;\n"
        "                    }\n                    i_2 = ((uint8_t)(i_2 + "
        "((uint8_t)1)));\n                }\n                continue;";
    CHECK(has(c, "if (i_2 == ((uint8_t)3)) {\n#line 2 \"m.kl\"\n                " + step));
    CHECK(has(c, "            {\n                if (i_2 == t_1) {\n                    break;\n"
                 "                }\n                i_2 = ((uint8_t)(i_2 + ((uint8_t)1)));\n"
                 "            }\n        }"));
}

TEST_CASE("arrays: a struct per array type, elements first, and an empty array holds one unused "
          "element") {
    const auto p = emit("fn f(a: [[u8; 2]; 3], b: [bool; 0]) -> u8 = a[2][1]\n");
    CHECK(p->out.problems.empty());
    const std::string& c = p->out.c;
    const std::size_t inner = c.find("typedef struct keel_arr2_u8 {\n    uint8_t v[2];\n}");
    const std::size_t outer =
        c.find("typedef struct keel_arr3_arr2_u8 {\n    keel_arr2_u8 v[3];\n}");
    REQUIRE(inner != std::string::npos);
    REQUIRE(outer != std::string::npos);
    CHECK(inner < outer);
    CHECK(has(c, "typedef struct keel_arr0_bool {\n    bool v[1];\n}"));
    CHECK(has(c, "return a_0.v[((uint64_t)2)].v[((uint64_t)1)];"));
}

TEST_CASE(
    "slices: a fat pointer, and a reference to an array becomes a slice where one is expected") {
    const auto p = emit("fn n(s: &[u32]) -> usize = s.len\n"
                        "fn f(a: &[u32; 4]) -> usize = n(a) + n(&a[1..=2]) + a.len\n");
    CHECK(p->out.problems.empty());
    const std::string& c = p->out.c;
    CHECK(has(c, "typedef struct keel_slice_u32 {\n    uint32_t* ptr;\n    uint64_t len;\n}"));
    CHECK(has(c, "uint64_t keel_m_n(keel_slice_u32 s_0)"));
    CHECK(has(c, "return ((uint64_t)s_0.len);"));
    CHECK(has(c, "keel_m_n(((keel_slice_u32){(a_1)->v, UINT64_C(4)}))"));
    CHECK(has(c, "((keel_slice_u32){(*a_1).v + ((uint64_t)1), (((uint64_t)2) + 1) - "
                 "((uint64_t)1)})"));
    CHECK(has(c, "UINT64_C(4)")); // a.len of an array is its length
}

TEST_CASE("op= through an index: the place is evaluated once") {
    const auto p = emit("fn g() -> usize = 0\nfn f(a: &mut [u8; 2]) {\n    a[g()] += 1\n}\n");
    CHECK(p->out.problems.empty());
    const std::string& c = p->out.c;
    CHECK(c.find("keel_m_g()") == c.rfind("keel_m_g()")); // one call: g's own lines say (void)
    CHECK(has(c, "uint64_t tmp_0 = keel_m_g();\n    (*a_0).v[tmp_0] = ((uint8_t)((*a_0).v[tmp_0] + "
                 "((uint8_t)1)));"));
}

TEST_CASE(
    "repeat: x evaluated once and copied into each element, and & of a value names a temporary") {
    const auto p = emit("fn s(a: &[u8; 3]) -> u8 = a[0]\nfn f() -> u8 = s(&[5u8; 3])\n");
    CHECK(p->out.problems.empty());
    const std::string& c = p->out.c;
    CHECK(has(c,
              "keel_arr3_u8 tmp_0 = {0};\n    for (uint64_t k_1 = 0; k_1 < UINT64_C(3); ++k_1) {\n"
              "        tmp_0.v[k_1] = ((uint8_t)5);\n    }"));
    CHECK(has(c, "keel_m_s((&tmp_0))"));
}

TEST_CASE("the runtime shim is embedded, header and source") {
    CHECK(has(std::string(keel::cgen::runtime_header()), "void keel_program_main(void);"));
    CHECK(has(std::string(keel::cgen::runtime_source()), "int main(int argc, char** argv)"));
    // KEEL-110: the arguments of `fn main(args: &[str])`, the exit status, and std.fs's files
    CHECK(has(std::string(keel::cgen::runtime_header()), "keel_str* keel_args(uint64_t* n);"));
    CHECK(has(std::string(keel::cgen::runtime_header()),
              "_Noreturn void keel_exit(int32_t status);"));
    CHECK(has(std::string(keel::cgen::runtime_source()), "int64_t keel_fs_open("));
}

TEST_CASE("--paranoid: each proven operation also checked, with where it stands (KEEL-059)") {
    const std::string src = "fn f(a: i8, b: i8, n: u32, x: i64) -> i8\n"
                            "    requires b != 0 && n < 8\n= (a + b) / b\n"
                            "fn g(x: i64) -> u8 = x as u8\n"
                            "fn h(x: u32, n: u32) -> u32 = x << n\n"
                            "fn k(a: [u8; 4], i: usize) -> u8 = a[i]\n"
                            "fn s(a: &[u8]) -> usize = a[1..=2].len\n"
                            "fn w(a: u8) -> u8 = a +% 1\n";
    const auto plain = emit(src);
    CHECK(!has(plain->out.c, "keel_trap"));
    const auto p = emit(src, true);
    CHECK(p->out.problems.empty());
    const std::string& c = p->out.c;
    CHECK(has(c, "if (__builtin_add_overflow(a_0, b_1, &tmp_0)) {\n"
                 "        keel_trap(\"arithmetic overflow\", \"m.kl:3:4\");"));
    CHECK(has(c, "if ((b_1) == 0) {\n        keel_trap(\"division by zero\", \"m.kl:3:3\");"));
    CHECK(has(c, "if ((b_1) == -1 && (tmp_0) == INT8_MIN) {"));
    CHECK(has(c, "if ((x_4) < 0 || (uint64_t)(x_4) > UINT64_C(255)) {"));
    CHECK(has(c, "if ((uint64_t)(n_6) >= UINT64_C(32)) {"));
    CHECK(has(c, "if ((uint64_t)(i_8) >= UINT64_C(4)) {"));
    CHECK(has(c, "(uint64_t)(((uint64_t)2)) >= (uint64_t)a_9.len || (uint64_t)(((uint64_t)1)) > "
                 "(uint64_t)(((uint64_t)2)) + 1) {\n        keel_trap(\"index out of bounds\", "
                 "\"m.kl:7:27\");"));
    CHECK(!has(c, "m.kl:8")); // a wrapping operator needs no check
}

TEST_CASE(
    "keel test: the harness lists the tests the filter keeps, expect stops a test (KEEL-060)") {
    const std::string src = "fn main() {}\n"
                            "test \"one \\\"quoted\\\"\" {\n    expect(1 == 1)\n}\n"
                            "test \"two\" {\n    expect(2 == 2)\n}\n";
    CHECK(!has(emit(src)->out.c, "test_0")); // keel build: no tests
    const auto all = emit(src, false, std::string());
    CHECK(all->out.problems.empty());
    CHECK(all->out.has_main);
    CHECK(has(all->out.c, "void keel_m_test_0(void) {"));
    CHECK(has(all->out.c, "    if (!(((int32_t)1) == ((int32_t)1))) {\n"
                          "        keel_expect_failed(\"m.kl:3:5\");\n    }"));
    CHECK(has(all->out.c, "static const char* const keel_test_names[] = {\n"
                          "    \"one \\042quoted\\042\",\n    \"two\",\n};"));
    CHECK(has(all->out.c, "keel_test_main(keel_test_names, keel_test_fns, UINT64_C(2), "
                          "UINT64_C(0));"));
    CHECK(!has(all->out.c, "keel_m_main();\n}")); // the harness, not main, is the program
    const auto two = emit(src, false, std::string("tw"));
    CHECK(has(two->out.c, "    keel_m_test_1,\n};"));
    CHECK(has(two->out.c, "UINT64_C(1), UINT64_C(1));"));
    const auto none = emit(src, false, std::string("zzz"));
    CHECK(has(none->out.c, "keel_test_main((const char* const*)0, (void (*const*)(void))0, "
                           "UINT64_C(0), UINT64_C(2));"));
}
