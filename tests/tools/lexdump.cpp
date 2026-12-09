// lexdump: the C++ lexer's whole output, the reference keelc/ is diffed against (KEEL-111,
// docs/architecture/13-bootstrap.md section 7). Usage:
//   lexdump [--quiet] <file>...
// For each file, in this order and format (keelc-lex prints the same):
//   file <path>
//   tok <lo> <hi> <line>:<col> [nl |end ]<kind>[ <text>][ first]
//       (keel check --dump-tokens, with the span; `first` when nothing precedes it on its line)
//   comment <lo> <hi> own|end                              (lex::comments)
//   diag <code> <lo> <hi> <message>                        (in the order reported)
//     label <lo> <hi> <text> / note <text> / help <text>
//   closed <token> 0|1                                     (lex::literal_closed, Str and Byte)
//   str <token> <hex bytes> / byte <token> <value>         (the decoders, on literals no
//   int <token> <base> <digits> <suffix or ->               diagnostic touches; parse_int on all)
// --quiet lexes every file and prints only the number of tokens: the benchmark's C++ side.
// Exit 0, or 2 when a file cannot be read.
#include "keel/diag.h"
#include "keel/lex.h"
#include "keel/support.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr std::string_view kHex = "0123456789ABCDEF";

std::string hex(std::string_view bytes) {
    std::string out;
    for (const char c : bytes) {
        const auto b = static_cast<unsigned char>(c);
        out += kHex[b >> 4U];
        out += kHex[b & 0xFU];
    }
    return out.empty() ? "-" : out;
}

std::string span_text(std::optional<keel::Span> s) {
    return s ? std::to_string(s->lo) + " " + std::to_string(s->hi) : "- -";
}

// Does any diagnostic touch [lo, hi)?
bool touched(std::span<const keel::Diagnostic> diags, std::uint32_t lo, std::uint32_t hi) {
    return std::ranges::any_of(diags, [&](const keel::Diagnostic& d) {
        if (!d.primary) {
            return false;
        }
        const keel::Span p = *d.primary;
        return (p.lo < hi && lo < p.hi) || (p.lo == p.hi && lo <= p.lo && p.lo <= hi);
    });
}

const char* suffix_name(std::optional<keel::lex::IntSuffix> s) {
    static constexpr std::array<const char*, 10> kNames{"u8", "u16", "u32", "u64", "usize",
                                                        "i8", "i16", "i32", "i64", "isize"};
    return s ? kNames.at(static_cast<std::size_t>(*s)) : "-";
}

void dump_diags(std::span<const keel::Diagnostic> diags, std::ostream& out) {
    for (const keel::Diagnostic& d : diags) {
        out << "diag " << keel::code_name(d.code) << ' ' << span_text(d.primary) << ' ' << d.message
            << '\n';
        for (const keel::Label& l : d.labels) {
            out << "  label " << span_text(l.span) << ' ' << l.text << '\n';
        }
        for (const std::string& n : d.notes) {
            out << "  note " << n << '\n';
        }
        if (d.help) {
            out << "  help " << *d.help << '\n';
        }
    }
}

// What the decoders make of each literal: string and byte literals that are closed and that no
// diagnostic touches, and every integer literal.
void dump_literals(const std::vector<keel::lex::Token>& tokens, const keel::Interner& names,
                   std::span<const keel::Diagnostic> diags, std::ostream& out) {
    for (std::size_t i = 0; i < tokens.size(); ++i) {
        const keel::lex::Token& t = tokens[i];
        if (!t.text.valid()) {
            continue;
        }
        const std::string_view s = names.str(t.text);
        if (t.kind == keel::lex::Kind::Str || t.kind == keel::lex::Kind::Byte) {
            const bool closed = keel::lex::literal_closed(t.kind, s);
            out << "closed " << i << ' ' << (closed ? 1 : 0) << '\n';
            if (closed && !touched(diags, t.span.lo, t.span.hi)) {
                if (t.kind == keel::lex::Kind::Str) {
                    out << "str " << i << ' ' << hex(keel::lex::decode_string(s)) << '\n';
                } else {
                    out << "byte " << i << ' ' << unsigned{keel::lex::decode_byte(s)} << '\n';
                }
            }
        } else if (t.kind == keel::lex::Kind::Int) {
            const keel::lex::IntLiteral lit = keel::lex::parse_int(s);
            out << "int " << i << ' ' << lit.base << ' ' << (lit.digits.empty() ? "-" : lit.digits)
                << ' ' << suffix_name(lit.suffix) << '\n';
        }
    }
}

void dump_file(const std::string& path, const std::string& text, std::ostream& out) {
    keel::SourceMap sources;
    const keel::FileId file = sources.add(path, text);
    keel::Interner names;
    keel::CollectingSink sink;
    const std::vector<keel::lex::Token> tokens =
        keel::lex::lex(file, sources.text(file), names, sink);
    const std::vector<bool> breaks = keel::lex::statement_breaks(tokens);
    out << "file " << path << '\n';
    for (std::size_t i = 0; i < tokens.size(); ++i) {
        out << "tok " << tokens[i].span.lo << ' ' << tokens[i].span.hi << ' '
            << keel::lex::dump(tokens[i], breaks[i], sources, names)
            << (tokens[i].first_column ? " first" : "") << '\n';
    }
    for (const keel::lex::Comment& c : keel::lex::comments(file, sources.text(file))) {
        out << "comment " << c.span.lo << ' ' << c.span.hi << (c.own_line ? " own" : " end")
            << '\n';
    }
    const std::vector<keel::Diagnostic>& diags = sink.reported();
    dump_diags(diags, out);
    dump_literals(tokens, names, diags, out);
}

} // namespace

int main(int argc, char** argv) {
    const std::vector<std::string> args(argv + 1, argv + argc);
    const bool quiet = !args.empty() && args[0] == "--quiet";
    std::size_t total = 0;
    for (std::size_t a = quiet ? 1 : 0; a < args.size(); ++a) {
        std::ifstream in(args[a], std::ios::binary);
        if (!in) {
            std::cerr << "lexdump: cannot read " << args[a] << '\n';
            return 2;
        }
        const std::string text{std::istreambuf_iterator<char>(in), {}};
        if (quiet) {
            keel::SourceMap sources;
            const keel::FileId file = sources.add(args[a], text);
            keel::Interner names;
            keel::CollectingSink sink;
            total += keel::lex::lex(file, sources.text(file), names, sink).size();
        } else {
            dump_file(args[a], text, std::cout);
        }
    }
    if (quiet) {
        std::cout << total << " tokens\n";
    }
    return 0;
}
