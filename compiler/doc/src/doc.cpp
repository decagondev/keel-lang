// Includes its own public header first, which proves the header is self-contained.
#include "keel/doc.h"

#include "keel/fmt.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <deque>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// keel doc (KEEL-101): every rule is in manual/keel-doc.1.md. The declarations are printed by
// keel fmt's printer from copies of the items with their bodies taken off, so they look exactly
// like formatted source.

namespace keel::doc {
namespace {

[[nodiscard]] std::string escape(std::string_view s) {
    std::string out;
    for (const char c : s) {
        switch (c) {
        case '&':
            out += "&amp;";
            break;
        case '<':
            out += "&lt;";
            break;
        case '>':
            out += "&gt;";
            break;
        case '"':
            out += "&quot;";
            break;
        default:
            out += c;
        }
    }
    return out;
}

// A link target keel doc writes as it is: a web address, a page or an anchor. Anything else
// (`javascript:`, spaces) is not a link, and the text is shown as written.
[[nodiscard]] bool safe_url(std::string_view u) {
    if (u.empty() || u.find_first_of(" \t\"'<>") != std::string_view::npos) {
        return false;
    }
    const std::size_t colon = u.find(':');
    if (colon == std::string_view::npos) {
        return true; // relative
    }
    const std::string_view scheme = u.substr(0, colon);
    return scheme == "https" || scheme == "http" || scheme == "mailto";
}

[[nodiscard]] std::string inline_html(std::string_view s);

// `[text](url)` at s[i], when url is one keel doc links to: written, and i moved past it.
// NOLINTNEXTLINE(misc-no-recursion): the text is inline text
bool link(std::string_view s, std::size_t& i, std::string& out) {
    const std::size_t mid = s.find("](", i + 1);
    const std::size_t end = mid == std::string_view::npos ? mid : s.find(')', mid + 2);
    if (end == std::string_view::npos || !safe_url(s.substr(mid + 2, end - mid - 2))) {
        return false;
    }
    out += "<a href=\"" + escape(s.substr(mid + 2, end - mid - 2)) + "\">" +
           inline_html(s.substr(i + 1, mid - i - 1)) + "</a>";
    i = end + 1;
    return true;
}

// `code`, **strong**, *emphasis* and [text](url) in one line of text.
// NOLINTNEXTLINE(misc-no-recursion): strong and emphasis hold inline text
[[nodiscard]] std::string inline_html(std::string_view s) {
    std::string out;
    std::size_t i = 0;
    while (i < s.size()) {
        const char c = s[i];
        if (c == '`') {
            const std::size_t end = s.find('`', i + 1);
            if (end != std::string_view::npos) {
                out += "<code>" + escape(s.substr(i + 1, end - i - 1)) + "</code>";
                i = end + 1;
                continue;
            }
        } else if (c == '*' && i + 1 < s.size() && s[i + 1] == '*') {
            const std::size_t end = s.find("**", i + 2);
            if (end != std::string_view::npos && end > i + 2) {
                out += "<strong>" + inline_html(s.substr(i + 2, end - i - 2)) + "</strong>";
                i = end + 2;
                continue;
            }
        } else if (c == '*' && i + 1 < s.size() && s[i + 1] != ' ') {
            const std::size_t end = s.find('*', i + 1);
            if (end != std::string_view::npos && s[end - 1] != ' ') {
                out += "<em>" + inline_html(s.substr(i + 1, end - i - 1)) + "</em>";
                i = end + 1;
                continue;
            }
        } else if (c == '[' && link(s, i, out)) {
            continue;
        }
        out += escape(s.substr(i, 1));
        ++i;
    }
    return out;
}

[[nodiscard]] std::string trim(std::string_view s) {
    const std::size_t a = s.find_first_not_of(" \t\r");
    if (a == std::string_view::npos) {
        return {};
    }
    return std::string(s.substr(a, s.find_last_not_of(" \t\r") - a + 1));
}

// The text of a `///` comment: each line without its `///` and the one space after it.
[[nodiscard]] std::string doc_text(std::string_view raw) {
    std::string out;
    std::size_t at = 0;
    while (at < raw.size()) {
        const std::size_t nl = raw.find('\n', at);
        std::string_view line = raw.substr(at, nl == std::string_view::npos ? nl : nl - at);
        line.remove_prefix(std::min(line.find_first_not_of(" \t"), line.size()));
        if (line.starts_with("///")) {
            line.remove_prefix(3);
            if (line.starts_with(' ')) {
                line.remove_prefix(1);
            }
        }
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) {
            line.remove_suffix(1);
        }
        out += std::string(line) + "\n";
        at = nl == std::string_view::npos ? raw.size() : nl + 1;
    }
    return out;
}

// The first sentence of a comment's first paragraph, as plain text for the index.
[[nodiscard]] std::string first_sentence(const std::string& text) {
    std::string para;
    std::size_t at = 0;
    while (at < text.size()) {
        const std::size_t nl = text.find('\n', at);
        const std::string line = trim(text.substr(at, nl - at));
        at = nl == std::string::npos ? text.size() : nl + 1;
        if (line.empty() || line.starts_with("```")) {
            if (!para.empty()) {
                break;
            }
            continue;
        }
        para += (para.empty() ? "" : " ") + line;
    }
    const std::size_t dot = para.find(". ");
    return dot == std::string::npos ? para : para.substr(0, dot + 1);
}

struct Entry {
    std::string anchor;
    std::string title;
    std::string decl; // formatted source
    std::string doc;  // HTML
    std::string summary;
    std::vector<std::string> marks;
    std::string where; // file:line
    bool is_private = false;
    bool hidden_fields = false; // a struct with private fields not shown
};

class Writer {
  public:
    Writer(const Interner& names, const SourceMap& sources, const Options& options)
        : names_(&names), sources_(&sources), options_(&options) {}

    // keel-lsp(1) hover: the declaration an entry shows.
    std::string declaration(const ast::Item& it) { return print(stripped(it)); }

    std::vector<Entry> entries(const Unit& u) {
        std::vector<Entry> out;
        for (const ast::Item* it : u.module->items) {
            item(*it, u, out);
        }
        return out;
    }

  private:
    [[nodiscard]] std::string text(Symbol s) const { return std::string(names_->str(s)); }

    // One item laid out by keel fmt, with nothing around it.
    [[nodiscard]] std::string print(const ast::Item& it) const {
        const std::array<const ast::Item*, 1> one{&it};
        ast::Module m;
        m.items = one;
        std::string out = fmt::print(m, *names_, "");
        while (!out.empty() && out.back() == '\n') {
            out.pop_back();
        }
        return out;
    }

    // A copy without what is not API: a fn's body (a spec fn keeps its meaning), a lemma's proof,
    // a law's `by`.
    // NOLINTNEXTLINE(misc-no-recursion): a trait's or an impl's members, one level
    const ast::Item& stripped(const ast::Item& it) {
        if (it.kind == ast::ItemKind::Fn) {
            const auto& f = ast::as<ast::FnItem>(it);
            if (f.is_spec && !f.is_lemma) {
                return it;
            }
            ast::FnItem& c = fns_.emplace_back(f);
            c.body = nullptr;
            return c;
        }
        if (it.kind == ast::ItemKind::Law) {
            ast::LawItem& c = laws_.emplace_back(ast::as<ast::LawItem>(it));
            c.proof = nullptr;
            return c;
        }
        if (it.kind == ast::ItemKind::Trait || it.kind == ast::ItemKind::Impl) {
            std::vector<const ast::Item*>& members = lists_.emplace_back();
            const std::span<const ast::Item* const> its = it.kind == ast::ItemKind::Trait
                                                              ? ast::as<ast::TraitItem>(it).items
                                                              : ast::as<ast::ImplItem>(it).items;
            for (const ast::Item* m : its) {
                members.push_back(&stripped(*m));
            }
            if (it.kind == ast::ItemKind::Trait) {
                ast::TraitItem& c = traits_.emplace_back(ast::as<ast::TraitItem>(it));
                c.items = members;
                return c;
            }
            ast::ImplItem& c = impls_.emplace_back(ast::as<ast::ImplItem>(it));
            c.items = members;
            return c;
        }
        return it;
    }

    [[nodiscard]] std::string where(Span sp) const {
        return std::string(sources_->path(sp.file)) + ":" +
               std::to_string(sources_->line_col(sp.file, sp.lo).line);
    }
    [[nodiscard]] std::string comment(const ast::Item& it) const {
        if (it.doc.lo == it.doc.hi) {
            return {};
        }
        return doc_text(sources_->text(it.doc.file).substr(it.doc.lo, it.doc.len()));
    }

    void add(std::vector<Entry>& out, std::string title, const ast::Item& it,
             const ast::Item& shown, const Unit& u) {
        Entry e;
        e.anchor = anchor(title);
        e.title = std::move(title);
        e.decl = print(shown);
        const std::string c = comment(it);
        e.doc = markdown(c);
        e.summary = first_sentence(c);
        e.where = where(it.span);
        e.is_private = !it.is_pub && it.kind != ast::ItemKind::Impl;
        if (it.is_trusted) {
            e.marks.emplace_back("trusted");
        }
        if (it.kind == ast::ItemKind::Fn && ast::as<ast::FnItem>(it).is_extern) {
            e.marks.push_back("extern " + text(ast::as<ast::FnItem>(it).abi));
        }
        const bool compiler_written = it.is_trusted && (it.kind == ast::ItemKind::Struct ||
                                                        (u.in_std && it.kind == ast::ItemKind::Fn &&
                                                         !ast::as<ast::FnItem>(it).is_extern &&
                                                         ast::as<ast::FnItem>(it).body == nullptr));
        if (compiler_written) {
            e.marks.emplace_back("compiler-written");
        }
        out.push_back(std::move(e));
    }

    [[nodiscard]] static std::string anchor(std::string_view title) {
        std::string out;
        for (const char c : title) {
            out += c == ' ' ? '-' : c;
        }
        return out;
    }

    [[nodiscard]] std::string type_name(const ast::Type* t) const {
        if (t == nullptr || t->kind != ast::TypeKind::Named) {
            return "?";
        }
        const auto& n = ast::as<ast::NamedType>(*t);
        return n.path.empty() ? "?" : text(n.path.back().name);
    }

    [[nodiscard]] bool shown(const ast::Item& it) const {
        return it.is_pub || options_->private_items;
    }

    void item(const ast::Item& it, const Unit& u, std::vector<Entry>& out) {
        switch (it.kind) {
        case ast::ItemKind::Fn:
            if (shown(it)) {
                add(out, text(ast::as<ast::FnItem>(it).name.name), it, stripped(it), u);
            }
            return;
        case ast::ItemKind::Struct:
            if (shown(it)) {
                struct_entry(ast::as<ast::StructItem>(it), u, out);
            }
            return;
        case ast::ItemKind::Enum:
            if (shown(it)) {
                add(out, text(ast::as<ast::EnumItem>(it).name.name), it, it, u);
            }
            return;
        case ast::ItemKind::Alias:
            if (shown(it)) {
                add(out, text(ast::as<ast::AliasItem>(it).name.name), it, it, u);
            }
            return;
        case ast::ItemKind::Const: {
            const auto& c = ast::as<ast::ConstItem>(it);
            if (shown(it) && !c.is_assert) {
                add(out, text(c.name.name), it, it, u);
            }
            return;
        }
        case ast::ItemKind::Trait:
            if (shown(it)) {
                add(out, text(ast::as<ast::TraitItem>(it).name.name), it, stripped(it), u);
            }
            return;
        case ast::ItemKind::Law:
            if (shown(it)) {
                add(out, text(ast::as<ast::LawItem>(it).name.name), it, stripped(it), u);
            }
            return;
        case ast::ItemKind::Impl:
            impl_entries(ast::as<ast::ImplItem>(it), u, out);
            return;
        case ast::ItemKind::Use:
        case ast::ItemKind::Test:
        case ast::ItemKind::Error:
            return;
        }
    }

    // A struct's public fields (or all, with --private).
    void struct_entry(const ast::StructItem& st, const Unit& u, std::vector<Entry>& out) {
        std::vector<ast::Field>& fields = fields_.emplace_back();
        for (const ast::Field& f : st.fields) {
            if (f.is_pub || options_->private_items) {
                fields.push_back(f);
            }
        }
        ast::StructItem& c = structs_.emplace_back(st);
        c.fields = fields;
        add(out, text(st.name.name), st, c, u);
        out.back().hidden_fields = fields.size() < st.fields.size();
    }

    // An inherent impl's methods, each as `Type.name`; a trait impl as one entry.
    void impl_entries(const ast::ImplItem& im, const Unit& u, std::vector<Entry>& out) {
        const std::string type = type_name(im.type);
        if (!im.trait_path.empty()) {
            std::string trait;
            for (const ast::Ident& seg : im.trait_path) {
                trait += (trait.empty() ? "" : ".") + text(seg.name);
            }
            add(out, "impl " + trait + " for " + type, im, stripped(im), u);
            return;
        }
        for (const ast::Item* m : im.items) {
            if (m->kind == ast::ItemKind::Fn && shown(*m)) {
                add(out, type + "." + text(ast::as<ast::FnItem>(*m).name.name), *m, stripped(*m),
                    u);
            }
        }
    }

    const Interner* names_;
    const SourceMap* sources_;
    const Options* options_;
    // The copies printed in place of the items (deques: their addresses stay put).
    std::deque<ast::FnItem> fns_;
    std::deque<ast::LawItem> laws_;
    std::deque<ast::TraitItem> traits_;
    std::deque<ast::ImplItem> impls_;
    std::deque<ast::StructItem> structs_;
    std::deque<std::vector<ast::Field>> fields_;
    std::deque<std::vector<const ast::Item*>> lists_;
};

// What the site's stylesheet has no rule for.
constexpr std::string_view kDocStyle =
    ".entry{margin:1.6rem 0;padding-top:.4rem;border-top:1px solid var(--line,#ddd)}"
    ".entry h3{margin:.2rem 0}.entry .decl{margin:.4rem 0}"
    ".marks{font-size:.85rem;color:var(--muted,#666)}"
    ".marks .mark{display:inline-block;border:1px solid currentColor;border-radius:.6rem;"
    "padding:0 .45rem;margin-right:.4rem}"
    ".marks .private{color:#a33}.marks .src{font-family:monospace}"
    ".hidden-fields{font-style:italic;color:var(--muted,#666)}";

[[nodiscard]] std::string shell(const std::string& title, const std::string& heading,
                                const std::string& side, const std::string& body) {
    return "<!doctype html>\n<html lang=\"en\" data-theme=\"light\">\n<head>\n<meta "
           "charset=\"utf-8\"><meta name=\"viewport\" content=\"width=device-width, "
           "initial-scale=1\">\n<title>" +
           escape(title) +
           " · Keel API</title>\n<link rel=\"stylesheet\" href=\"style.css\">\n<style>" +
           std::string(kDocStyle) +
           "</style>\n</head>\n<body>\n<header class=\"top\">\n  <a class=\"brand\" "
           "href=\"index.html\"><span class=\"mark\">⟂</span> keel</a>\n  <nav class=\"tabs\"><a "
           "class=\"active\" href=\"index.html\">" +
           escape(heading) +
           "</a></nav>\n</header>\n<div class=\"layout\">\n  <aside class=\"side\">" + side +
           "</aside>\n  <main class=\"content\">" + body +
           "</main>\n</div>\n<footer>Generated by <code>keel doc</code> (keel-doc(1)) from the "
           "declarations, contracts and <code>///</code> comments</footer>\n</body></html>\n";
}

[[nodiscard]] std::string module_list(std::span<const Unit> units, std::string_view current) {
    std::string out = "<div class=\"group\"><h4>Modules</h4>";
    for (const Unit& u : units) {
        out += "<a" + std::string(u.page == current ? " class=\"current\"" : "") + " href=\"" +
               escape(u.page) + ".html\">" + escape(u.name) + "</a>";
    }
    return out + "</div>";
}

} // namespace

namespace {

// The block structure of a comment, one line at a time: paragraphs, lists, fenced code.
class Blocks {
  public:
    void line(std::string_view raw) {
        const std::string l = trim(raw);
        if (l.starts_with("```")) {
            fence();
        } else if (in_code_) {
            code_ += std::string(raw) + "\n";
        } else if (l.empty()) {
            flush();
            end_list();
        } else if (l.starts_with("- ")) {
            flush();
            if (!in_list_) {
                out_ += "<ul>\n";
                in_list_ = true;
            }
            out_ += "<li>" + inline_html(l.substr(2)) + "</li>\n";
        } else if (in_list_) {           // a line after a list item continues it
            out_.erase(out_.size() - 6); // "</li>\n"
            out_ += " " + inline_html(l) + "</li>\n";
        } else {
            para_ += (para_.empty() ? "" : " ") + l;
        }
    }
    std::string finish() {
        if (in_code_) { // an unclosed block: shown as it is
            code_block();
        }
        flush();
        end_list();
        return std::move(out_);
    }

  private:
    void fence() {
        if (in_code_) {
            code_block();
            in_code_ = false;
            return;
        }
        flush();
        end_list();
        in_code_ = true;
    }
    void code_block() {
        out_ += "<pre><code class=\"language-keel\">" + escape(code_) + "</code></pre>\n";
        code_.clear();
    }
    void flush() {
        if (!para_.empty()) {
            out_ += "<p>" + inline_html(para_) + "</p>\n";
            para_.clear();
        }
    }
    void end_list() {
        if (in_list_) {
            out_ += "</ul>\n";
            in_list_ = false;
        }
    }

    std::string out_;
    std::string para_;
    std::string code_;
    bool in_list_ = false;
    bool in_code_ = false;
};

} // namespace

std::string markdown(std::string_view text) {
    Blocks b;
    std::size_t at = 0;
    while (at <= text.size()) {
        const std::size_t nl = text.find('\n', at);
        b.line(text.substr(at, nl == std::string_view::npos ? text.size() - at : nl - at));
        at = nl == std::string_view::npos ? text.size() + 1 : nl + 1;
    }
    return b.finish();
}

std::vector<Page> render(std::span<const Unit> units, const Interner& names,
                         const SourceMap& sources, const Options& options) {
    Writer w(names, sources, options);
    std::vector<Page> pages;
    std::string index = "<div class=\"manhead\"><span>" + escape(options.title) +
                        "</span><span>Keel API</span><span>" + escape(options.title) +
                        "</span></div>\n<h1>" + escape(options.title) +
                        "</h1>\n<table>\n<thead><tr><th>Module</th><th>Items</th><th>"
                        "</th></tr></thead>\n<tbody>\n";
    for (const Unit& u : units) {
        const std::vector<Entry> entries = w.entries(u);
        std::string side =
            module_list(units, u.page) + "<div class=\"group\"><h4>" + escape(u.name) + "</h4>";
        std::string body = "<div class=\"manhead\"><span>" + escape(u.name) +
                           "</span><span>Keel API</span><span>" + escape(options.title) +
                           "</span></div>\n<h1>" + escape(u.name) + "</h1>\n";
        if (entries.empty()) {
            body += "<p>Nothing public.</p>\n";
        }
        for (const Entry& e : entries) {
            side += "<a href=\"#" + escape(e.anchor) + "\">" + escape(e.title) + "</a>";
            body += R"(<section class="entry" id=")" + escape(e.anchor) + "\">\n<h3><code>" +
                    escape(e.title) +
                    "</code></h3>\n<pre class=\"decl\"><code "
                    "class=\"language-keel\">" +
                    escape(e.decl) + "</code></pre>\n";
            if (e.hidden_fields) {
                body += "<p class=\"hidden-fields\">and private fields</p>\n";
            }
            body += "<p class=\"marks\">";
            if (e.is_private) {
                body += "<span class=\"mark private\">private</span>";
            }
            for (const std::string& m : e.marks) {
                body += "<span class=\"mark\">" + escape(m) + "</span>";
            }
            body +=
                "<span class=\"src\">" + escape(e.where) + "</span></p>\n" + e.doc + "</section>\n";
        }
        side += "</div>";
        pages.push_back({u.page + ".html", shell(u.name, options.title, side, body)});
        const std::string summary =
            entries.empty() ? std::string() : inline_html(entries.front().summary);
        index += "<tr><td><a href=\"" + escape(u.page) + ".html\"><code>" + escape(u.name) +
                 "</code></a></td><td>" + std::to_string(entries.size()) + "</td><td>" + summary +
                 "</td></tr>\n";
    }
    index += "</tbody>\n</table>\n";
    pages.insert(pages.begin(), {"index.html", shell(options.title, options.title,
                                                     module_list(units, ""), index)});
    pages.push_back({"style.css", std::string(stylesheet())});
    return pages;
}

std::string declaration(const ast::Item& item, const Interner& names) {
    const SourceMap sources;
    const Options options;
    Writer w(names, sources, options);
    return w.declaration(item);
}

std::string comment(const ast::Item& item, const SourceMap& sources) {
    if (item.doc.lo == item.doc.hi) {
        return {};
    }
    return doc_text(sources.text(item.doc.file).substr(item.doc.lo, item.doc.len()));
}

} // namespace keel::doc
