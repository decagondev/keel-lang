// keel-audit(1) (KEEL-087): the collector over a checked program's units, and its two reports.
#include "audit.h"

#include "keel/ast.h"
#include "keel/resolve.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <map>
#include <set>
#include <string_view>
#include <system_error>
#include <tuple>
#include <utility>

#ifndef KEEL_COMPILER_C_LINES
#define KEEL_COMPILER_C_LINES 0
#endif

namespace keel::driver {

namespace {

// A code line holds something but whitespace and a `//` comment (keel-lexical(7) has no other).
bool code_line(std::string_view text) {
    const std::size_t at = text.find_first_not_of(" \t\r");
    return at != std::string_view::npos && !text.substr(at).starts_with("//");
}

// A function item of a unit, for naming what a statement or call is in.
struct FnSpan {
    Span span;
    std::string name;
};

class Collector {
  public:
    Collector(const CompilerContext& ctx, Audit& out) : ctx_(&ctx), out_(&out) {}

    void run() {
        for (const CompilerContext::Unit& u : ctx_->units) {
            if (u.module == nullptr) {
                continue;
            }
            const bool in_std = u.name.starts_with("std.");
            if (in_std) {
                out_->stdlib.modules.push_back(u.name);
            } else if (out_->std_only) {
                continue; // --std: the generated root is no program
            }
            AuditPart& part = in_std ? out_->stdlib : out_->program;
            std::vector<FnSpan> fns;
            for (const ast::Item* it : u.module->items) {
                item(*it, "", in_std, part, fns);
            }
            statements(*u.module, fns, part);
            if (!in_std) {
                device_addresses(u.file, fns, part);
            }
            count(u.file, part);
        }
        for (AuditPart* p : {&out_->program, &out_->stdlib}) {
            std::ranges::sort(p->modules);
            std::ranges::stable_sort(p->items, [](const AuditItem& a, const AuditItem& b) {
                return std::tie(a.file, a.line) < std::tie(b.file, b.line);
            });
        }
    }

  private:
    // NOLINTNEXTLINE(misc-no-recursion): an impl's members
    void item(const ast::Item& it, const std::string& owner, bool in_std, AuditPart& part,
              std::vector<FnSpan>& fns) {
        if (it.kind == ast::ItemKind::Impl) {
            const auto& im = ast::as<ast::ImplItem>(it);
            const std::string type = type_name(im.type);
            for (const ast::Item* member : im.items) {
                item(*member, type, in_std, part, fns);
            }
            return;
        }
        if (it.kind == ast::ItemKind::Struct && it.is_trusted) {
            const auto& s = ast::as<ast::StructItem>(it);
            add(part, "trusted struct", std::string(ctx_->names.str(s.name.name)), it.span, true);
            return;
        }
        if (it.kind != ast::ItemKind::Fn) {
            return;
        }
        const auto& f = ast::as<ast::FnItem>(it);
        const std::string name =
            (owner.empty() ? "" : owner + ".") + std::string(ctx_->names.str(f.name.name));
        fns.push_back({it.span, name});
        if (f.is_extern) {
            add(part, "extern fn", name, it.span, false);
        } else if (it.is_trusted) {
            add(part, "trusted fn", name, it.span, in_std && f.body == nullptr);
        }
    }

    // `assume` and `trusted { }`, wherever they are.
    void statements(const ast::Module& m, const std::vector<FnSpan>& fns, AuditPart& part) {
        ast::walk(m, ctx_->names, [&](const ast::NodeInfo& n) {
            if (n.kind == "assume" || n.kind == "trusted") {
                add(part, n.kind == "assume" ? "assume" : "trusted block", enclosing(fns, n.span),
                    n.span, false);
            }
        });
    }

    // std.mmio(3): each use of `at` in the program's code is a claim that an address is a device.
    void device_addresses(FileId file, const std::vector<FnSpan>& fns, AuditPart& part) {
        if (!ctx_->resolution) {
            return;
        }
        const resolve::Resolution& r = *ctx_->resolution;
        std::vector<Span> spans;
        for (const auto& [node, use] : r.uses) {
            if (!use.def.valid() || use.span.file != file) {
                continue;
            }
            const resolve::Def& d = r.defs[use.def];
            if (d.kind == resolve::DefKind::Fn && d.module < r.modules.size() &&
                r.modules[d.module] == "std.mmio" && ctx_->names.str(d.name) == "at") {
                spans.push_back(use.span);
            }
        }
        for (const Span& s : spans) {
            add(part, "device address", enclosing(fns, s), s, false);
        }
    }

    [[nodiscard]] static std::string enclosing(const std::vector<FnSpan>& fns, Span at) {
        for (const FnSpan& f : fns) {
            if (f.span.contains(at)) {
                return f.name;
            }
        }
        return "";
    }

    [[nodiscard]] std::string type_name(const ast::Type* t) const {
        if (t == nullptr || t->kind != ast::TypeKind::Named) {
            return "";
        }
        const auto& n = ast::as<ast::NamedType>(*t);
        return n.path.empty() ? "" : std::string(ctx_->names.str(n.path.back().name));
    }

    void add(AuditPart& part, std::string kind, std::string name, Span span, bool compiler) {
        const std::uint32_t first = ctx_->sources.line_col(span.file, span.lo).line;
        const std::uint32_t last =
            ctx_->sources.line_col(span.file, span.hi > span.lo ? span.hi - 1 : span.lo).line;
        AuditItem a{.kind = std::move(kind),
                    .name = std::move(name),
                    .file = std::string(ctx_->sources.path(span.file)),
                    .line = first,
                    .lines = 0,
                    .compiler_written = compiler};
        for (std::uint32_t l = first; l <= last; ++l) {
            if (code_line(ctx_->sources.line_text(span.file, l))) {
                ++a.lines;
                trusted_[span.file].insert(l);
            }
        }
        part.items.push_back(std::move(a));
    }

    void count(FileId file, AuditPart& part) {
        const std::uint32_t n = ctx_->sources.line_count(file);
        for (std::uint32_t l = 1; l <= n; ++l) {
            if (code_line(ctx_->sources.line_text(file, l))) {
                ++part.code_lines;
            }
        }
        part.trusted_lines += trusted_[file].size();
    }

    const CompilerContext* ctx_;
    Audit* out_;
    std::map<FileId, std::set<std::uint32_t>> trusted_; // each line once, however many items
};

} // namespace

std::string percent_text(double p) {
    std::array<char, 32> buf{};
    const auto [end, err] =
        std::to_chars(buf.data(), buf.data() + buf.size(), p, std::chars_format::fixed, 1);
    return err == std::errc() ? std::string(buf.data(), end) : std::string("?");
}

namespace {

// A JSON string: quotes, backslashes and control characters escaped.
std::string json_string(std::string_view s) {
    static constexpr std::string_view kHex = "0123456789abcdef";
    std::string out(1, '"');
    for (const char c : s) {
        const auto u = static_cast<unsigned char>(c);
        if (c == '"' || c == '\\') {
            out += '\\';
            out += c;
        } else if (u < 0x20) {
            out += R"(\u00)";
            out += kHex[u >> 4U];
            out += kHex[u & 0xFU];
        } else {
            out += c;
        }
    }
    return out + '"';
}

// `"key": value`, after a comma unless it is the first.
std::string field(std::string_view key, const std::string& value, bool first = false) {
    return std::string(first ? "" : ", ") + json_string(key) + ": " + value;
}

std::string items_text(const AuditPart& p) {
    std::string out;
    for (const AuditItem& i : p.items) {
        out += i.file + ":" + std::to_string(i.line) + "  " + i.kind + "  " +
               (i.name.empty() ? "-" : i.name) + "  " + std::to_string(i.lines) +
               (i.lines == 1 ? " line" : " lines") +
               (i.compiler_written ? "  compiler-written" : "") + "\n";
    }
    return out;
}

std::string ratio_text(const AuditPart& p) {
    return std::to_string(p.trusted_lines) + " of " + std::to_string(p.code_lines) +
           " code lines trusted (" + percent_text(p.percent()) + "%)\n";
}

std::string part_json(const AuditPart& p, bool modules, const std::string& name) {
    std::string out = "{";
    bool first = true;
    if (!name.empty()) {
        out += field("name", json_string(name), first);
        first = false;
    }
    if (modules) {
        std::string list = "[";
        for (std::size_t i = 0; i < p.modules.size(); ++i) {
            list += (i == 0 ? "" : ", ") + json_string(p.modules[i]);
        }
        out += field("modules", list + "]", first);
        first = false;
    }
    std::string items = "[";
    for (std::size_t i = 0; i < p.items.size(); ++i) {
        const AuditItem& a = p.items[i];
        items += std::string(i == 0 ? "" : ", ") + "{" + field("kind", json_string(a.kind), true) +
                 field("name", json_string(a.name)) + field("file", json_string(a.file)) +
                 field("line", std::to_string(a.line)) + field("lines", std::to_string(a.lines)) +
                 field("compiler_written", a.compiler_written ? "true" : "false") + "}";
    }
    out += field("items", items + "]", first) +
           field("trusted_lines", std::to_string(p.trusted_lines)) +
           field("code_lines", std::to_string(p.code_lines)) +
           field("percent", percent_text(p.percent())) + "}";
    return out;
}

std::string module_list(const AuditPart& p) {
    std::string out;
    for (const std::string& m : p.modules) {
        out += (out.empty() ? "" : ", ") + m;
    }
    return out;
}

} // namespace

double AuditPart::percent() const {
    return code_lines == 0
               ? 0.0
               : 100.0 * static_cast<double>(trusted_lines) / static_cast<double>(code_lines);
}

Audit collect_audit(const CompilerContext& ctx, std::string name, bool std_only) {
    Audit a;
    a.name = std::move(name);
    a.std_only = std_only;
    a.compiler_c_lines = KEEL_COMPILER_C_LINES;
    Collector(ctx, a).run();
    return a;
}

std::string audit_text(const Audit& a) {
    std::string out;
    if (!a.std_only) {
        out += items_text(a.program);
        out += (a.program.items.empty() ? "" : "\n") + a.name + ": " + ratio_text(a.program);
    }
    const std::string std_items = items_text(a.stdlib);
    if (!std_items.empty()) {
        out += (a.std_only ? "" : "\n") + std_items + "\n";
    }
    out += "std (" + module_list(a.stdlib) + "): " + ratio_text(a.stdlib);
    const bool compiler =
        std::ranges::any_of(a.stdlib.items, [](const AuditItem& i) { return i.compiler_written; });
    if (compiler) {
        out += "keel writes the C of the compiler-written functions: " +
               std::to_string(a.compiler_c_lines) + " lines, in no ratio\n";
    }
    return out;
}

std::string audit_json(const Audit& a) {
    std::string out = "{";
    if (!a.std_only) {
        out += field("program", part_json(a.program, false, a.name), true);
    }
    out += field("std", part_json(a.stdlib, true, ""), a.std_only) +
           field("compiler_c_lines", std::to_string(a.compiler_c_lines)) + "}\n";
    return out;
}

} // namespace keel::driver
