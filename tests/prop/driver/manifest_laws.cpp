// Laws of keel.toml (keel.toml(5), KEEL-055), on generated text.
//   TOML-001  read_manifest is total: on any text it returns, reports only D0001 and D0002, each
//             at a place inside the text, and gives a manifest exactly when it reported nothing
//   TOML-002  a keel.toml written from generated valid values (in any key order, with comments,
//             blank lines and escapes) reads back to those values
#include "manifest.h"

#include "keel/diag.h"
#include "keel/support.h"
#include "law.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace {

using keel::driver::Manifest;

// Fragments keel.toml is made of, right and wrong, so random text is often nearly valid.
rc::Gen<std::string> fragment() {
    static const std::vector<std::string> pieces{"[package]",
                                                 "[build]",
                                                 "[proof]",
                                                 "[deps]",
                                                 "[[x]]",
                                                 "[a.b]",
                                                 "[",
                                                 "]",
                                                 "name",
                                                 "version",
                                                 "keel",
                                                 "target",
                                                 "cc",
                                                 "opt",
                                                 "jobs",
                                                 "timeout_ms",
                                                 "solver",
                                                 "std",
                                                 "builtin",
                                                 "boot",
                                                 "linker_script",
                                                 "optt",
                                                 " = ",
                                                 "=",
                                                 "\"demo\"",
                                                 "\"0.1.0\"",
                                                 "\"0.4\"",
                                                 "\"native\"",
                                                 "\"z3\"",
                                                 "\"cvc5\"",
                                                 "\"\\u00e9\"",
                                                 "\"\\uD800\"",
                                                 "\"\\q\"",
                                                 "\"",
                                                 "'x'",
                                                 "\"\"\"",
                                                 "{ builtin = true }",
                                                 "{",
                                                 "}",
                                                 ",",
                                                 "true",
                                                 "false",
                                                 "0",
                                                 "3",
                                                 "-1",
                                                 "1_000",
                                                 "02",
                                                 "1.5",
                                                 "99999999999999999999",
                                                 "#",
                                                 "# c",
                                                 "\n",
                                                 "\r\n",
                                                 " ",
                                                 "\t",
                                                 ".",
                                                 "\x01",
                                                 "\xC3\xA9"};
    return rc::gen::oneOf(rc::gen::elementOf(pieces), rc::gen::arbitrary<std::string>());
}

rc::Gen<std::string> text() {
    return rc::gen::map(rc::gen::container<std::vector<std::string>>(fragment()),
                        [](const std::vector<std::string>& parts) {
                            std::string out;
                            for (const std::string& p : parts) {
                                out += p;
                            }
                            return out;
                        });
}

// A TOML basic string for `s`, escaping what must be (and, at random, what may be).
std::string quoted(const std::string& s, bool escape_more) {
    std::string out = "\"";
    for (const char c : s) {
        if (c == '"') {
            out += "\\\"";
        } else if (c == '\\') {
            out += "\\\\";
        } else if (c == '\t') {
            out += escape_more ? "\\t" : "\t";
        } else if (escape_more && c == 'a') {
            out += "\\u0061";
        } else {
            out += c;
        }
    }
    return out + "\"";
}

// Half the time a value from `gen`, else nothing.
template <typename T> std::optional<T> maybe(const rc::Gen<T>& gen) {
    if (*rc::gen::arbitrary<bool>()) {
        return *gen;
    }
    return std::nullopt;
}

} // namespace

LAW("TOML-001",
    "read_manifest is total, reports only D0001 and D0002 inside the text, and gives "
    "a manifest exactly when it reported nothing",
    [] {
        const std::string t = *text();
        keel::SourceMap sources;
        const keel::FileId file = sources.add("keel.toml", t);
        keel::CollectingSink sink;
        const std::optional<Manifest> m = keel::driver::read_manifest(
            t, file, sink,
            *rc::gen::elementOf(std::vector<std::string>{"0.0.0", "0.4.2", "1.0.0-dev"}));
        RC_ASSERT(m.has_value() == sink.reported().empty());
        for (const keel::Diagnostic& d : sink.reported()) {
            RC_ASSERT((d.code == keel::Code::D0001 || d.code == keel::Code::D0002));
            RC_ASSERT(d.primary.has_value());
            RC_ASSERT(d.primary->lo <= d.primary->hi);
            RC_ASSERT(d.primary->hi <= t.size());
            for (const keel::Label& l : d.labels) {
                RC_ASSERT(l.span.hi <= t.size());
            }
        }
    });

LAW("TOML-002", "a keel.toml written from valid values reads back to those values", [] {
    const auto letter = rc::gen::elementOf(std::string("abcxyzABZ"));
    const auto tail = rc::gen::container<std::string>(rc::gen::elementOf(std::string("abz09_-")));
    const std::string name = std::string(1, *letter) + *tail;
    const std::string version = std::to_string(*rc::gen::inRange(0, 100)) + "." +
                                std::to_string(*rc::gen::inRange(0, 100)) + "." +
                                std::to_string(*rc::gen::inRange(0, 100));
    const std::optional<std::string> cc = maybe(rc::gen::nonEmpty(rc::gen::container<std::string>(
        rc::gen::elementOf(std::string("cc lang-\"\\\tax_=#[]{}")))));
    const std::optional<int> opt = maybe(rc::gen::inRange(0, 4));
    const std::optional<std::uint32_t> timeout = maybe(rc::gen::inRange<std::uint32_t>(1, 1000000));
    const std::optional<std::uint32_t> jobs = maybe(rc::gen::inRange<std::uint32_t>(0, 1025));
    // (A plain bool: RC_PRE's expression capture must not hold the optional's string.)
    const bool blank_cc = cc.has_value() && cc->find_first_not_of(" \t") == std::string::npos;
    RC_PRE(!blank_cc);
    const bool escape_more = *rc::gen::arbitrary<bool>();
    const auto blank = [] { return *rc::gen::elementOf(std::vector<std::string>{"", " ", "\t"}); };
    const auto comment = [&] {
        return *rc::gen::elementOf(std::vector<std::string>{"", " # note", "\t#"});
    };

    // Each table's lines, shuffled; the tables shuffled too.
    std::vector<std::vector<std::string>> tables;
    std::vector<std::string> package{"name" + blank() + "=" + blank() + quoted(name, escape_more),
                                     "version = " + quoted(version, escape_more)};
    tables.push_back(package);
    std::vector<std::string> build{"target = \"native\""};
    if (cc) {
        build.push_back("cc = " + quoted(*cc, escape_more));
    }
    if (opt) {
        build.push_back("opt = " + std::to_string(*opt));
    }
    tables.push_back(build);
    std::vector<std::string> proof{"solver = \"z3\""};
    if (timeout) {
        proof.push_back("timeout_ms = " + std::to_string(*timeout));
    }
    if (jobs) {
        proof.push_back("jobs = " + std::to_string(*jobs));
    }
    tables.push_back(proof);
    tables.push_back({"std = { builtin = true }"});
    const std::vector<std::string> headers{"[package]", "[build]", "[proof]", "[deps]"};
    std::vector<std::size_t> order{0, 1, 2, 3};
    std::rotate(order.begin(), order.begin() + *rc::gen::inRange(0, 4), order.end());
    std::string toml = *rc::gen::elementOf(std::vector<std::string>{"", "# keel.toml\n", "\n"});
    for (const std::size_t i : order) {
        toml += headers[i] + comment() + "\n";
        std::vector<std::string> lines = tables[i];
        std::rotate(lines.begin(),
                    lines.begin() + *rc::gen::inRange<std::ptrdiff_t>(
                                        0, static_cast<std::ptrdiff_t>(lines.size())),
                    lines.end());
        for (const std::string& l : lines) {
            toml += blank() + l + comment() + (escape_more ? "\r\n" : "\n");
        }
        toml += *rc::gen::elementOf(std::vector<std::string>{"", "\n", "   \n"});
    }

    keel::SourceMap sources;
    const keel::FileId file = sources.add("keel.toml", toml);
    keel::CollectingSink sink;
    const std::optional<Manifest> m = keel::driver::read_manifest(toml, file, sink, "0.4.2");
    RC_ASSERT(sink.reported().empty());
    RC_ASSERT(m.has_value());
    RC_ASSERT(m->name == name);
    RC_ASSERT(m->version == version);
    RC_ASSERT(m->target == std::string("native"));
    RC_ASSERT(m->cc == cc);
    RC_ASSERT(m->opt == opt);
    RC_ASSERT(m->timeout_ms == timeout);
    RC_ASSERT(m->jobs == jobs);
});
