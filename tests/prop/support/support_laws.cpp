// Laws SUP-001..SUP-009 (docs/architecture/01 §3, living/ASSURANCE_LEDGER.md).
#include "keel/support.h"
#include "law.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace {

// Source text built from pieces that stress line and column logic: ASCII, CR/LF, 2/3/4-byte UTF-8,
// tabs, and stray bytes that are not valid UTF-8.
rc::Gen<std::string> gen_source() {
    const std::vector<std::string> pieces = {"a",
                                             "Z",
                                             " ",
                                             "\t",
                                             "\n",
                                             "\r\n",
                                             "é",
                                             "⟂",
                                             "😀",
                                             std::string("\x80", 1),
                                             std::string("\xff", 1)};
    return rc::gen::map(rc::gen::container<std::vector<std::string>>(rc::gen::elementOf(pieces)),
                        [](const std::vector<std::string>& parts) {
                            std::string s;
                            for (const auto& p : parts) {
                                s += p;
                            }
                            return s;
                        });
}

// Offsets where a UTF-8 character starts, plus end of text.
std::vector<std::uint32_t> char_boundaries(std::string_view text) {
    std::vector<std::uint32_t> out;
    for (std::uint32_t i = 0; i < text.size(); ++i) {
        if ((static_cast<unsigned char>(text[i]) & 0xC0U) != 0x80U) {
            out.push_back(i);
        }
    }
    out.push_back(static_cast<std::uint32_t>(text.size()));
    return out;
}

} // namespace

LAW("SUP-001", "str(intern(s)) == s, even after the caller's buffer changes",
    [](const std::string& s) {
        keel::Interner names;
        std::string buffer = s;
        const keel::Symbol sym = names.intern(buffer);
        buffer.assign(buffer.size(), '\x01'); // the interner must own its copy (mutation M5)
        RC_ASSERT(names.str(sym) == s);
        RC_ASSERT(s.empty() || names.intern(s) == sym);
    });

LAW("SUP-002", "intern(a) == intern(b) <==> a == b",
    [](const std::string& a, const std::string& b) {
        keel::Interner names;
        RC_ASSERT((names.intern(a) == names.intern(b)) == (a == b));
    });

LAW("SUP-003", "offset(line_col(o)) == o on character boundaries", [] {
    const std::string text = *gen_source();
    keel::SourceMap sm;
    const keel::FileId f = sm.add("p.kl", text);
    for (std::uint32_t o : char_boundaries(text)) {
        RC_ASSERT(sm.offset(f, sm.line_col(f, o)) == o);
    }
});

LAW("SUP-004", "line_col is strictly monotonic on character boundaries", [] {
    const std::string text = *gen_source();
    keel::SourceMap sm;
    const keel::FileId f = sm.add("p.kl", text);
    const auto bounds = char_boundaries(text);
    for (std::size_t i = 1; i < bounds.size(); ++i) {
        RC_ASSERT(sm.line_col(f, bounds[i - 1]) < sm.line_col(f, bounds[i]));
    }
});

LAW("SUP-005", "arena allocations are aligned and never overlap", [] {
    const auto block = *rc::gen::inRange<std::size_t>(16, 1024);
    const auto requests = *rc::gen::container<std::vector<std::pair<std::size_t, int>>>(
        rc::gen::pair(rc::gen::inRange<std::size_t>(0, 600), rc::gen::inRange(0, 9)));
    keel::Arena arena{block};
    std::vector<std::pair<unsigned char*, std::size_t>> got;
    for (std::size_t i = 0; i < requests.size(); ++i) {
        const auto [size, shift] = requests[i];
        const std::size_t align = std::size_t{1} << shift;
        auto* p = static_cast<unsigned char*>(arena.allocate(size, align));
        RC_ASSERT(reinterpret_cast<std::uintptr_t>(p) % align == 0);
        std::fill_n(p, size, static_cast<unsigned char>(i)); // ASan flags any out-of-block write
        got.emplace_back(p, size);
    }
    for (std::size_t i = 0; i < got.size(); ++i) { // a later write over an earlier block shows here
        const auto [p, size] = got[i];
        RC_ASSERT(std::all_of(p, p + size,
                              [&](unsigned char c) { return c == static_cast<unsigned char>(i); }));
    }
});

LAW("SUP-006", "arena.copy(s) == s, and survives further allocation",
    [](const std::vector<std::string>& ss) {
        keel::Arena arena{64};
        std::vector<std::string_view> copies;
        for (const auto& s : ss) {
            copies.push_back(arena.copy(s));
            static_cast<void>(arena.allocate(*rc::gen::inRange<std::size_t>(0, 200), 8));
        }
        for (std::size_t i = 0; i < ss.size(); ++i) {
            RC_ASSERT(copies[i] == ss[i]);
        }
    });

LAW("SUP-007", "Result holds exactly what it was built with", [](int v, const std::string& e) {
    const keel::Result<int, std::string> ok = v;
    const keel::Result<int, std::string> bad = keel::err(e);
    RC_ASSERT(ok.ok() && ok.value() == v && ok.value_or(v + 1) == v);
    RC_ASSERT(!bad.ok() && bad.error() == e);
});

LAW("SUP-008", "merge is the smallest span containing both", [] {
    const auto a0 = *rc::gen::inRange<std::uint32_t>(0, 1000);
    const auto a1 = *rc::gen::inRange<std::uint32_t>(a0, 1001);
    const auto b0 = *rc::gen::inRange<std::uint32_t>(0, 1000);
    const auto b1 = *rc::gen::inRange<std::uint32_t>(b0, 1001);
    const keel::FileId f{0};
    const keel::Span a{f, a0, a1};
    const keel::Span b{f, b0, b1};
    const keel::Span m = a.merge(b);
    RC_ASSERT(m.contains(a) && m.contains(b));
    RC_ASSERT(m.lo == std::min(a0, b0) && m.hi == std::max(a1, b1));
});

LAW("SUP-009", "re-interning returns the original symbol however many strings were added",
    [](const std::vector<std::string>& ss) {
        keel::Interner names;
        std::vector<keel::Symbol> first;
        for (const auto& s : ss) {
            first.push_back(names.intern(s));
        }
        for (std::size_t i = 0; i < ss.size(); ++i) {
            RC_ASSERT(names.intern(ss[i]) == first[i]);
            RC_ASSERT(names.str(first[i]) == ss[i]);
        }
    });
