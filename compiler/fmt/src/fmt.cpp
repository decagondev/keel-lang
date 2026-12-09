// Includes its own public header first, which proves the header is self-contained.
#include "keel/fmt.h"

#include "keel/lex.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// The canonical printer (KEEL-014). Every rule is in manual/keel-fmt.1.md LAYOUT. Expressions are
// printed on one line with the fewest parentheses that keep their grouping (the grouping rules are
// ast::op_info, shared with the parser), so parse(print(m)) gives m back (law PARSE-001).

namespace keel::fmt {
namespace {

using ast::Assoc;
using ast::ExprKind;

// NOLINTBEGIN(misc-no-recursion): tree depth is bounded by the parser's nesting limit (P0006)
class Printer {
  public:
    Printer(const Interner& names, std::string_view source, std::span<const lex::Comment> comments)
        : names_(&names), source_(source) {
        for (const lex::Comment& c : comments) {
            remarks_.push_back({c.span.lo, c.span.hi, c.own_line, false});
        }
    }

    std::string module(const ast::Module& m) {
        std::vector<Span> slots;
        for (const ast::Item* it : m.items) {
            slots.push_back(item_span(*it));
        }
        const Layout lay = layout(0, static_cast<std::uint32_t>(source_.size()), slots);
        items(m.items, lay, true);
        out_ += notes(lay.closing, 0, !m.items.empty());
        return std::move(out_);
    }

    // The comments no container had a place for (keel-fmt(1) rule 16): F0001 each.
    [[nodiscard]] std::vector<std::pair<std::uint32_t, std::uint32_t>> misplaced() const {
        std::vector<std::pair<std::uint32_t, std::uint32_t>> out;
        for (const Remark& r : remarks_) {
            if (!r.claimed) {
                out.emplace_back(r.lo, r.hi);
            }
        }
        return out;
    }

  private:
    // ---- Comments and blank lines (keel-fmt(1) rules 16 and 17, KEEL-100)
    //
    // A container (the module, a block, a struct's fields, an enum's variants, an impl's or a
    // trait's items, a match's arms, a fn's contracts, a loop's clauses) has slots, and the gaps
    // between them. When the container is printed, layout() claims each comment in one of its
    // gaps: one on its own line above the next slot (or before the closing brace, when none
    // follows), one at the end of a line after the slot that ends there (or after the opening
    // brace). A comment inside a slot is the slot's own containers' to claim. One that no
    // container claims has no place: F0001. Claiming is the same each time a container is
    // printed, so the printer's trial layouts may print one twice.

    struct Remark {
        std::uint32_t lo = 0;
        std::uint32_t hi = 0;
        bool own_line = false;
        bool claimed = false;
    };
    struct Note {
        std::string text;
        bool blank_before = false; // a blank line before it in the source
    };
    struct SlotNotes {
        std::vector<Note> leading;
        std::string trailing;      // an end-of-line comment after it; empty if none
        bool blank_before = false; // a blank line before it, after what precedes it
    };
    struct Layout {
        std::vector<SlotNotes> slots;
        std::string header; // an end-of-line comment after the opening brace
        std::vector<Note> closing;
        [[nodiscard]] bool any() const {
            return !header.empty() || !closing.empty() ||
                   std::any_of(slots.begin(), slots.end(), [](const SlotNotes& s) {
                       return !s.leading.empty() || !s.trailing.empty();
                   });
        }
    };

    [[nodiscard]] std::string remark_text(const Remark& r) const {
        std::string_view t = source_.substr(r.lo, r.hi - r.lo);
        while (!t.empty() && (t.back() == ' ' || t.back() == '\t' || t.back() == '\r')) {
            t.remove_suffix(1);
        }
        return std::string(t);
    }
    [[nodiscard]] std::size_t newlines(std::uint32_t a, std::uint32_t b) const {
        if (a >= b || b > source_.size()) {
            return 0;
        }
        const std::string_view gap = source_.substr(a, b - a);
        return static_cast<std::size_t>(std::count(gap.begin(), gap.end(), '\n'));
    }
    [[nodiscard]] bool has_remark(std::uint32_t lo, std::uint32_t hi) const {
        return std::any_of(remarks_.begin(), remarks_.end(),
                           [&](const Remark& r) { return r.lo >= lo && r.lo < hi; });
    }
    // The first `c` at or after `from` that is not in a comment (headers hold no strings).
    [[nodiscard]] std::uint32_t find_char(char c, std::uint32_t from) const {
        for (std::size_t i = from; i < source_.size(); ++i) {
            if (source_[i] == '/' && i + 1 < source_.size() && source_[i + 1] == '/') {
                i = source_.find('\n', i);
                if (i == std::string_view::npos) {
                    break;
                }
            } else if (source_[i] == c) {
                return static_cast<std::uint32_t>(i);
            }
        }
        return static_cast<std::uint32_t>(source_.size());
    }

    // Claims the comments in the gaps of a container whose inside is [lo, hi) and whose slots,
    // in order, are `slots`.
    Layout layout(std::uint32_t lo, std::uint32_t hi, std::span<const Span> slots) {
        Layout out;
        out.slots.resize(slots.size());
        std::vector<Element> order;
        for (std::size_t i = 0; i < slots.size(); ++i) {
            order.push_back({slots[i].lo, slots[i].hi, &out.slots[i].blank_before});
        }
        std::vector<std::pair<std::size_t, Note>> leading; // by slot; slots.size(): closing
        std::vector<std::uint32_t> leading_lo;
        for (Remark& r : remarks_) {
            if (r.lo < lo || r.lo >= hi ||
                std::any_of(slots.begin(), slots.end(),
                            [&](const Span& sl) { return r.lo >= sl.lo && r.lo < sl.hi; })) {
                continue;
            }
            std::size_t next = 0;
            while (next < slots.size() && slots[next].lo < r.hi) {
                ++next;
            }
            if (!r.own_line) { // at the end of a line: after the slot before it, or the brace
                if (next > 0 && newlines(slots[next - 1].hi, r.lo) == 0) {
                    out.slots[next - 1].trailing = remark_text(r);
                    r.claimed = true;
                } else if (next == 0 && newlines(lo, r.lo) == 0) {
                    out.header = remark_text(r);
                    r.claimed = true;
                }
                continue; // otherwise after something that is not a slot: F0001
            }
            r.claimed = true;
            leading.emplace_back(next, Note{remark_text(r), false});
            leading_lo.push_back(r.lo);
        }
        place(out, leading, leading_lo, order);
        return out;
    }
    struct Element { // a slot or an own-line comment, in source order, for blank lines
        std::uint32_t lo = 0;
        std::uint32_t hi = 0;
        bool* blank = nullptr;
    };
    // Each note to its slot (or the closing notes); then whether each element has a blank line
    // before it.
    void place(Layout& out, std::vector<std::pair<std::size_t, Note>>& leading,
               const std::vector<std::uint32_t>& leading_lo, std::vector<Element>& order) const {
        const std::size_t slots = out.slots.size();
        for (auto& [slot, note] : leading) {
            std::vector<Note>& to = slot < slots ? out.slots[slot].leading : out.closing;
            to.push_back(std::move(note));
        }
        std::size_t k = 0;
        for (std::size_t i = 0; i <= slots; ++i) {
            std::vector<Note>& to = i < slots ? out.slots[i].leading : out.closing;
            for (Note& n : to) {
                order.push_back({leading_lo[k], leading_lo[k] + 1, &n.blank_before});
                ++k;
            }
        }
        std::sort(order.begin(), order.end(),
                  [](const Element& a, const Element& b) { return a.lo < b.lo; });
        for (std::size_t i = 1; i < order.size(); ++i) { // never before the first
            const std::uint32_t prev_end = remark_end(order[i - 1]);
            *order[i].blank = newlines(prev_end, order[i].lo) >= 2;
        }
    }
    template <typename E> [[nodiscard]] std::uint32_t remark_end(const E& e) const {
        // an own-line comment's element is its first byte: it ends at its line's end
        if (e.hi == e.lo + 1) {
            const std::size_t nl = source_.find('\n', e.lo);
            return static_cast<std::uint32_t>(nl == std::string_view::npos ? source_.size() : nl);
        }
        return e.hi;
    }

    // Notes, one per line at `indent` levels, each after a blank line if it had one; the first
    // one's blank line left out when `first_blank_given` (rule 2 has put one there already).
    [[nodiscard]] static std::string notes(const std::vector<Note>& ns, std::size_t indent,
                                           bool first_blank_given = false) {
        std::string out;
        for (std::size_t i = 0; i < ns.size(); ++i) {
            if (ns[i].blank_before && (i != 0 || !first_blank_given)) {
                out += '\n';
            }
            out += pad(indent) + ns[i].text + "\n";
        }
        return out;
    }
    // For a list built as a string: each line begins with its newline. A slot's line, after its
    // notes and blank line, with its end-of-line comment.
    [[nodiscard]] static std::string slot_line(const SlotNotes& sn, std::size_t indent,
                                               const std::string& content) {
        std::string out;
        for (const Note& n : sn.leading) {
            out += std::string(n.blank_before ? "\n" : "") + "\n" + pad(indent) + n.text;
        }
        out += std::string(sn.blank_before ? "\n" : "") + "\n" + pad(indent) + content;
        return sn.trailing.empty() ? out : out + " " + sn.trailing;
    }
    // The closing notes one level in, then the closing brace at the current level; `}` alone
    // when the list is empty and holds no comment.
    [[nodiscard]] std::string close_lines(const Layout& lay, bool empty) const {
        if (empty && lay.closing.empty() && lay.header.empty()) {
            return "}";
        }
        std::string out;
        for (const Note& n : lay.closing) {
            out += std::string(n.blank_before ? "\n" : "") + "\n" + pad(indent_ + 1) + n.text;
        }
        return out + "\n" + pad(indent_) + "}";
    }
    // An end-of-line comment after what out_ has just ended with a newline.
    void trail(const std::string& comment) {
        if (!comment.empty() && !out_.empty() && out_.back() == '\n') {
            out_.insert(out_.size() - 1, " " + comment);
        }
    }
    // The leading notes and the blank lines of slot `i` of a list whose items always have a blank
    // line between them (rules 2 and 14), before the slot is printed.
    void lead(const SlotNotes& sn, bool blank_given) {
        out_ += notes(sn.leading, indent_, blank_given);
        if (!sn.leading.empty() && sn.blank_before) {
            out_ += '\n';
        }
    }

    // From its doc comment or first attribute, which come before the keyword.
    [[nodiscard]] static Span item_span(const ast::Item& it) {
        Span sp = it.span;
        if (it.doc.lo != it.doc.hi && it.doc.lo < sp.lo) {
            sp.lo = it.doc.lo;
        }
        for (const ast::Attr& a : it.attrs) {
            sp.lo = std::min(sp.lo, a.span.lo);
        }
        return sp;
    }

    // Items at the top level or in an impl or trait (rules 2 and 14).
    void items(std::span<const ast::Item* const> its, const Layout& lay, bool top) {
        const ast::Item* prev = nullptr;
        for (std::size_t i = 0; i < its.size(); ++i) {
            const ast::Item* it = its[i];
            const bool both_use = top && prev != nullptr && prev->kind == ast::ItemKind::Use &&
                                  it->kind == ast::ItemKind::Use;
            const bool blank = prev != nullptr && !both_use;
            if (blank) {
                out_ += '\n'; // one blank line between items; `use` lines stay together
            }
            lead(lay.slots[i], blank);
            item(*it);
            trail(lay.slots[i].trailing);
            prev = it;
        }
    }
    void line_start() { out_.append(4 * indent_, ' '); }
    [[nodiscard]] std::string text(Symbol s) const { return std::string(names_->str(s)); }

    void doc(const ast::Item& it) {
        if (it.doc.lo == it.doc.hi || it.doc.hi > source_.size()) {
            return;
        }
        std::string_view lines = source_.substr(it.doc.lo, it.doc.len());
        while (!lines.empty()) {
            const std::size_t end = lines.find('\n');
            std::string_view line = lines.substr(0, end);
            line.remove_prefix(std::min(line.find_first_not_of(" \t"), line.size()));
            while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) {
                line.remove_suffix(1);
            }
            line_start();
            out_ += line;
            out_ += '\n';
            lines = end == std::string_view::npos ? std::string_view() : lines.substr(end + 1);
        }
    }

    [[nodiscard]] static std::string pad(std::size_t levels) {
        std::string spaces(4 * levels, ' '); // not braced: {n, ' '} would be two characters
        return spaces;
    }

    void item(const ast::Item& it) {
        KEEL_ASSERT(it.kind != ast::ItemKind::Error, "fmt::print on a module with syntax errors");
        doc(it);
        line_start();
        for (const ast::Attr& a : it.attrs) { // one per line, at the item's column (W5)
            out_ += "@" + text(a.name.name);
            if (!a.args.empty()) {
                out_ += "(";
                for (std::size_t i = 0; i < a.args.size(); ++i) {
                    out_ += (i == 0 ? "" : ", ") + expr(*a.args[i]);
                }
                out_ += ")";
            }
            out_ += "\n" + pad(indent_);
        }
        const std::string pub =
            std::string(it.is_pub ? "pub " : "") + (it.is_trusted ? "trusted " : "");
        switch (it.kind) {
        case ast::ItemKind::Use:
            out_ += "use " + use(ast::as<ast::UseItem>(it)) + "\n";
            return;
        case ast::ItemKind::Const: {
            const auto& c = ast::as<ast::ConstItem>(it);
            if (c.is_assert) { // `const _ = assert(c)` (keel-layout(7))
                out_ += pub + "const _" + (c.type != nullptr ? ": " + type(*c.type) : "") +
                        " = assert(" + expr(*c.value) + ")\n";
                return;
            }
            out_ += pub + "const " + text(c.name.name) + ": " + type(*c.type) + " = " +
                    expr(*c.value) + "\n";
            return;
        }
        case ast::ItemKind::Struct:
            struct_item(ast::as<ast::StructItem>(it), pub);
            return;
        case ast::ItemKind::Enum:
            enum_item(ast::as<ast::EnumItem>(it), pub);
            return;
        case ast::ItemKind::Alias: {
            const auto& al = ast::as<ast::AliasItem>(it);
            out_ += pub + "type " + text(al.name.name) + " = " + type(*al.type);
            if (al.where != nullptr) {
                out_ += " where " + head(*al.where);
            }
            out_ += "\n";
            return;
        }
        case ast::ItemKind::Impl:
            impl_item(ast::as<ast::ImplItem>(it));
            return;
        case ast::ItemKind::Trait:
            trait_item(ast::as<ast::TraitItem>(it), pub);
            return;
        case ast::ItemKind::Test: {
            const auto& te = ast::as<ast::TestItem>(it);
            out_ += "test " + text(te.name) + " " + block(*te.body, false) + "\n";
            return;
        }
        case ast::ItemKind::Fn:
            fn_item(ast::as<ast::FnItem>(it), pub);
            return;
        case ast::ItemKind::Law:
            law_item(ast::as<ast::LawItem>(it), pub);
            return;
        case ast::ItemKind::Error:
            break;
        }
        KEEL_UNREACHABLE("fmt::print on a module with syntax errors");
    }

    // Rule 12: one field per line; the invariant on the closing brace's line.
    void struct_item(const ast::StructItem& st, const std::string& pub) {
        out_ += pub + "struct " + text(st.name.name) +
                generics(st.type_params, st.bounds, st.const_params) + " {";
        const std::uint32_t open = find_char('{', st.name.span.hi);
        std::vector<Span> slots;
        for (const ast::Field& f : st.fields) {
            slots.push_back(f.span);
        }
        const std::uint32_t close =
            find_char('}', st.fields.empty() ? open + 1 : st.fields.back().span.hi);
        const Layout lay = layout(open + 1, close, slots);
        if (!lay.header.empty()) {
            out_ += " " + lay.header;
        }
        for (std::size_t i = 0; i < st.fields.size(); ++i) {
            const ast::Field& f = st.fields[i];
            out_ += slot_line(lay.slots[i], indent_ + 1,
                              (f.is_pub ? "pub " : "") + text(f.name.name) + ": " + type(*f.type));
        }
        out_ += close_lines(lay, st.fields.empty());
        if (st.invariant != nullptr) {
            out_ += " invariant " + head(*st.invariant);
        }
        out_ += "\n";
    }

    // Rule 12: an enum's variants on one line.
    // Rule 16: one variant per line when they carry comments.
    void enum_item(const ast::EnumItem& en, const std::string& pub) {
        out_ += pub + "enum " + text(en.name.name) +
                generics(en.type_params, en.bounds, en.const_params) + " {";
        const std::uint32_t open = find_char('{', en.name.span.hi);
        const std::uint32_t close = en.span.hi > 0 ? en.span.hi - 1 : open;
        std::vector<Span> slots;
        for (const ast::Variant& v : en.variants) {
            slots.push_back(v.span);
        }
        const Layout lay = layout(open + 1, close, slots);
        const auto variant = [&](const ast::Variant& v) {
            return text(v.name.name) + (v.payload.empty() ? "" : "(" + types(v.payload) + ")");
        };
        if (lay.any()) {
            if (!lay.header.empty()) {
                out_ += " " + lay.header;
            }
            for (std::size_t i = 0; i < en.variants.size(); ++i) {
                out_ += slot_line(lay.slots[i], indent_ + 1, variant(en.variants[i]));
            }
            out_ += close_lines(lay, en.variants.empty()) + "\n";
            return;
        }
        for (std::size_t i = 0; i < en.variants.size(); ++i) {
            out_ += (i == 0 ? " " : ", ") + variant(en.variants[i]);
        }
        out_ += en.variants.empty() ? "}\n" : " }\n";
    }

    // Rule 14: the items one level in, a blank line between them.
    // As an impl: the items one level in, a blank line between them (KEEL-028).
    void trait_item(const ast::TraitItem& tr, const std::string& pub) {
        out_ += pub + "trait " + text(tr.name.name) + generics(tr.type_params, {}) + " {";
        members(tr.items, tr.span);
    }

    void impl_item(const ast::ImplItem& im) {
        out_ += "impl" + generics(im.type_params, im.bounds, im.const_params) + " ";
        if (!im.trait_path.empty()) {
            out_ += path(im.trait_path) + " for ";
        }
        out_ += type(*im.type) + " {";
        members(im.items, im.span);
    }

    // An impl's or a trait's items, one level in, a blank line between them (rule 14), after its
    // `{`; then the `}`.
    void members(std::span<const ast::Item* const> its, Span whole) {
        const std::uint32_t close = whole.hi > 0 ? whole.hi - 1 : whole.lo;
        const std::uint32_t open = static_cast<std::uint32_t>(
            source_.rfind('{', its.empty() ? close : item_span(*its[0]).lo));
        std::vector<Span> slots;
        for (const ast::Item* it : its) {
            slots.push_back(item_span(*it));
        }
        const Layout lay = layout(open + 1, close, slots);
        if (its.empty() && !lay.any()) {
            out_ += "}\n";
            return;
        }
        if (!lay.header.empty()) {
            out_ += " " + lay.header;
        }
        out_ += "\n";
        ++indent_;
        items(its, lay, false);
        out_ += notes(lay.closing, indent_, !its.empty());
        --indent_;
        line_start();
        out_ += "}\n";
    }

    [[nodiscard]] std::string param(const ast::Param& p) {
        switch (p.self_kind) {
        case ast::SelfKind::Value:
            return "self";
        case ast::SelfKind::Ref:
            return "&self";
        case ast::SelfKind::RefMut:
            return "&mut self";
        case ast::SelfKind::None:
            break;
        }
        return text(p.name.name) + ": " + type(*p.type);
    }

    // Rule 15: the rule on the law's line; `by` starts the next one, in the law's column.
    void law_item(const ast::LawItem& law, const std::string& pub) {
        out_ += pub + "law " + text(law.name.name) + "(";
        for (std::size_t i = 0; i < law.params.size(); ++i) {
            out_ += (i == 0 ? "" : ", ") + param(law.params[i]);
        }
        out_ += "): " + expr(*law.rule);
        if (law.proof != nullptr) {
            out_ += "\n" + pad(indent_) + "by " + block(*law.proof, false);
        }
        out_ += "\n";
    }

    // Where a fn's signature ends: after its return type, or its `)`.
    [[nodiscard]] std::uint32_t signature_end(const ast::FnItem& fn) const {
        if (fn.ret != nullptr) {
            return fn.ret->span.hi;
        }
        const std::uint32_t from = fn.params.empty() ? fn.name.span.hi : fn.params.back().span.hi;
        const std::uint32_t paren = find_char(')', from);
        return paren < source_.size() ? paren + 1 : paren;
    }

    void fn_item(const ast::FnItem& fn, const std::string& pub) {
        out_ += pub + (fn.is_extern ? "extern " + text(fn.abi) + " " : "") +
                (fn.is_spec ? "spec " : "") + (fn.is_lemma ? "lemma " : "fn ") +
                text(fn.name.name) + generics(fn.type_params, fn.bounds, fn.const_params) + "(";
        for (std::size_t i = 0; i < fn.params.size(); ++i) {
            out_ += (i == 0 ? "" : ", ") + param(fn.params[i]);
        }
        out_ += ")";
        if (fn.ret != nullptr) {
            out_ += " -> " + type(*fn.ret);
        }
        Layout lay;
        if (!fn.contracts.empty()) { // the contracts' gaps: after the signature, before the body
            std::vector<Span> slots;
            for (const ast::Contract& c : fn.contracts) {
                slots.push_back(c.span);
            }
            const std::uint32_t body_lo = fn.body != nullptr ? fn.body->span.lo : fn.span.hi;
            lay = layout(signature_end(fn), body_lo, slots);
        }
        if (!lay.header.empty()) {
            out_ += " " + lay.header;
        }
        for (std::size_t i = 0; i < fn.contracts.size(); ++i) {
            const ast::Contract& c = fn.contracts[i];
            static constexpr std::array<std::string_view, 3> kWord = {"requires", "ensures",
                                                                      "decreases"};
            ++indent_; // a block inside a contract is indented under the contract
            const std::string clause =
                std::string(kWord.at(static_cast<std::size_t>(c.kind))) + " " + head(*c.expr);
            --indent_;
            out_ += slot_line(lay.slots[i], indent_ + 1, clause);
        }
        for (const Note& n : lay.closing) { // before the body, at its column
            out_ += std::string(n.blank_before ? "\n" : "") + "\n" + pad(indent_) + n.text;
        }
        if (fn.body == nullptr) { // a trait's method or an extern: the signature alone
            out_ += '\n';
            return;
        }
        // Rule 4: with contracts, the body starts on its own line at the item's column.
        out_ += fn.contracts.empty() ? " " : "\n" + pad(indent_);
        out_ +=
            fn.expr_body ? "= " + expr(*fn.body) : block(ast::as<ast::BlockExpr>(*fn.body), false);
        out_ += '\n';
    }

    // `<T, E>`: a generic's type parameters (KEEL-090); nothing when there are none.
    // `f::<u32>(a, b)`
    // NOLINTNEXTLINE(misc-no-recursion): through expr()
    std::string call(const ast::CallExpr& c) {
        std::string out = postfix_base(*c.callee);
        if (!c.type_args.empty()) {
            out += "::<" + types(c.type_args) + ">";
        }
        out += "(";
        for (std::size_t i = 0; i < c.args.size(); ++i) {
            out += (i == 0 ? "" : ", ") + open(*c.args[i]);
        }
        return out + ")";
    }

    // `<A, T: Ord + Copy>`
    [[nodiscard]] std::string generics(std::span<const ast::Ident> ps,
                                       std::span<const ast::TypeBound> bounds,
                                       std::span<const ast::ConstParam> consts = {}) {
        if (ps.empty()) {
            return {};
        }
        std::string out = "<";
        for (std::size_t i = 0; i < ps.size(); ++i) {
            out += (i == 0 ? "" : ", ");
            const auto c = std::find_if(consts.begin(), consts.end(),
                                        [&](const ast::ConstParam& p) { return p.index == i; });
            if (c != consts.end()) { // `const N: usize` (KEEL-125)
                out += "const " + text(ps[i].name) + ": " + type(*c->type);
                continue;
            }
            out += text(ps[i].name);
            std::string sep = ": ";
            for (const ast::TypeBound& b : bounds) {
                if (b.param == i) {
                    out += sep + text(b.name.name);
                    sep = " + ";
                }
            }
        }
        return out + ">";
    }
    [[nodiscard]] std::string use(const ast::UseItem& u) const { // `a.b` or `a.b.{x, y}`
        if (!u.braces) {
            return path(u.path);
        }
        return path(u.path) + ".{" + path(u.names, ", ") + "}";
    }
    [[nodiscard]] std::string path(std::span<const ast::Ident> segments,
                                   std::string_view sep = ".") const {
        std::string out;
        for (const ast::Ident& seg : segments) {
            out += (out.empty() ? "" : std::string(sep)) + text(seg.name);
        }
        return out;
    }

    [[nodiscard]] std::string type(const ast::Type& t) {
        switch (t.kind) {
        case ast::TypeKind::Ref: {
            const auto& r = ast::as<ast::RefType>(t);
            const std::string inner = type(*r.inner); // `& &u8`: `&&` would be the operator
            const bool space = !r.is_mut && inner.starts_with('&');
            return std::string(r.is_mut ? "&mut " : "&") + (space ? " " : "") + inner;
        }
        case ast::TypeKind::Ptr: {
            const auto& r = ast::as<ast::PtrType>(t);
            return std::string(r.is_mut ? "*mut " : "*") + type(*r.inner);
        }
        case ast::TypeKind::Array: {
            const auto& a = ast::as<ast::ArrayType>(t);
            return "[" + type(*a.elem) + "; " + open(*a.len) + "]";
        }
        case ast::TypeKind::Slice:
            return "[" + type(*ast::as<ast::SliceType>(t).elem) + "]";
        case ast::TypeKind::ConstArg: // `64` in `Buf<64>` (KEEL-125)
            return open(*ast::as<ast::ConstArgType>(t).value);
        case ast::TypeKind::Never:
            return "never";
        case ast::TypeKind::Unit:
            return "()";
        case ast::TypeKind::Named: {
            const auto& n = ast::as<ast::NamedType>(t);
            return path(n.path) + (n.args.empty() ? "" : "<" + types(n.args) + ">");
        }
        case ast::TypeKind::Error:
            break;
        }
        KEEL_UNREACHABLE("fmt::print on a module with syntax errors");
    }

    [[nodiscard]] std::string types(std::span<const ast::Type* const> ts) {
        std::string out;
        for (const ast::Type* t : ts) {
            out += (out.empty() ? "" : ", ") + type(*t);
        }
        return out;
    }

    // ---- Where `Path {` would start a block (keel-syntax(7), P0003)

    // An expression followed by a block or by further clauses: a struct literal in it, outside
    // brackets, is wrapped in parentheses.
    std::string head(const ast::Expr& e) {
        const bool saved = no_struct_;
        no_struct_ = true;
        std::string out = expr(e);
        no_struct_ = saved;
        return out;
    }
    // Inside brackets or braces struct literals need no parentheses.
    std::string open(const ast::Expr& e) {
        const bool saved = no_struct_;
        no_struct_ = false;
        std::string out = expr(e);
        no_struct_ = saved;
        return out;
    }

    // ---- Blocks and statements (rules 5, 6, 7 and 11)

    // Rule 7: a block inside an expression, or a loop body, holding one value or one statement that
    // fits on a line stays inline; a function
    // body (`inline_ok` false) always opens a new line.
    std::string block(const ast::BlockExpr& b, bool inline_ok = true) {
        const bool saved_no_struct = no_struct_;
        no_struct_ = false;
        std::string out = block_body(b, inline_ok);
        no_struct_ = saved_no_struct;
        return out;
    }
    std::string block_body(const ast::BlockExpr& b, bool inline_ok) {
        const bool remarks = has_remark(b.span.lo, b.span.hi); // rule 16: then never inline
        inline_ok = inline_ok && !remarks;
        if (b.stmts.empty() && b.tail == nullptr && !remarks) {
            return "{}";
        }
        if (inline_ok && b.stmts.empty()) {
            const std::string value = expr(*b.tail);
            if (value.find('\n') == std::string::npos) {
                return "{ " + value + " }";
            }
        }
        if (inline_ok && b.stmts.size() == 1 && b.tail == nullptr) { // one statement on one line
            std::string saved = std::move(out_);
            const std::size_t saved_indent = indent_;
            out_.clear();
            indent_ = 0;
            stmt(*b.stmts[0], true);
            std::string one = std::move(out_);
            out_ = std::move(saved);
            indent_ = saved_indent;
            one.pop_back(); // stmt() ends the line
            if (one.find('\n') == std::string::npos) {
                return "{ " + one + " }";
            }
        }
        std::vector<Span> slots;
        for (const ast::Stmt* st : b.stmts) {
            slots.push_back(st->span);
        }
        if (b.tail != nullptr) {
            slots.push_back(b.tail->span);
        }
        const Layout lay =
            layout(b.span.lo + 1, b.span.hi > b.span.lo ? b.span.hi - 1 : b.span.hi, slots);
        std::string saved = std::move(out_);
        out_ = lay.header.empty() ? "{\n" : "{ " + lay.header + "\n";
        ++indent_;
        for (std::size_t i = 0; i < b.stmts.size(); ++i) {
            const bool last = i + 1 == b.stmts.size() && b.tail == nullptr;
            out_ += notes(lay.slots[i].leading, indent_);
            if (lay.slots[i].blank_before) {
                out_ += '\n';
            }
            stmt(*b.stmts[i], last);
            trail(lay.slots[i].trailing);
        }
        if (b.tail != nullptr) {
            const SlotNotes& sn = lay.slots.back();
            out_ += notes(sn.leading, indent_);
            if (sn.blank_before) {
                out_ += '\n';
            }
            line_start();
            out_ += expr(*b.tail) + "\n";
            trail(sn.trailing);
        }
        out_ += notes(lay.closing, indent_);
        --indent_;
        line_start();
        out_ += "}";
        std::string result = std::move(out_);
        out_ = std::move(saved);
        return result;
    }

    void stmt(const ast::Stmt& s, bool last_without_tail) {
        line_start();
        switch (s.kind) {
        case ast::StmtKind::Let:
        case ast::StmtKind::Var:
            binding(s);
            break;
        case ast::StmtKind::Assign: {
            const auto& a = ast::as<ast::AssignStmt>(s);
            out_ += expr(*a.place) + " " + std::string(ast::spelling(a.op)) + " " + expr(*a.value);
            break;
        }
        case ast::StmtKind::Expr:
            out_ += expr(*ast::as<ast::ExprStmt>(s).expr);
            if (last_without_tail) {
                out_ += ";"; // rule 11: without it, this expression would be the block's value
            }
            break;
        case ast::StmtKind::Return: {
            const auto& r = ast::as<ast::ReturnStmt>(s);
            out_ += r.value == nullptr ? "return" : "return " + expr(*r.value);
            break;
        }
        case ast::StmtKind::While: {
            const auto& w = ast::as<ast::WhileStmt>(s);
            out_ +=
                "while " + head_operand(*w.cond) + loop_tail(w.clauses, *w.body, w.cond->span.hi);
            break;
        }
        case ast::StmtKind::For: {
            const auto& f = ast::as<ast::ForStmt>(s);
            out_ += "for " + text(f.var.name) + " in " + head_operand(*f.range) +
                    loop_tail(f.clauses, *f.body, f.range->span.hi);
            break;
        }
        case ast::StmtKind::Reveal: {
            const auto& r = ast::as<ast::RevealStmt>(s);
            out_ += "reveal " + path(r.path);
            if (r.fuel.valid()) {
                out_ += " with fuel " + text(r.fuel);
            }
            break;
        }
        case ast::StmtKind::Break:
            out_ += "break";
            break;
        case ast::StmtKind::Continue:
            out_ += "continue";
            break;
        case ast::StmtKind::Assert: // `assert(x)`: written parentheses touch the keyword
            out_ += keyword_operand("assert", *ast::as<ast::AssertStmt>(s).cond);
            break;
        case ast::StmtKind::Assume:
            out_ += keyword_operand("assume", *ast::as<ast::AssumeStmt>(s).cond);
            break;
        case ast::StmtKind::Trusted:
            out_ += "trusted " + block(*ast::as<ast::TrustedStmt>(s).body, false);
            break;
        case ast::StmtKind::Error:
            KEEL_UNREACHABLE("fmt::print on a module with syntax errors");
        }
        out_ += '\n';
    }

    std::string keyword_operand(std::string_view kw, const ast::Expr& e) {
        return std::string(kw) + (e.kind == ExprKind::Paren ? "" : " ") + expr(e);
    }

    // Rule 5: clauses each on their own line one level in, then the block on its own line; without
    // clauses the block opens on the loop's line. A loop body always opens a new line, like a
    // function body.
    // `after`: where the loop's head ends, its condition or range.
    std::string loop_tail(std::span<const ast::LoopClause> clauses, const ast::BlockExpr& body,
                          std::uint32_t after) {
        if (clauses.empty()) {
            return " " + block(body, true); // rule 7: a one-statement body may stay on the line
        }
        std::vector<Span> slots;
        for (const ast::LoopClause& c : clauses) {
            slots.push_back(c.span);
        }
        const Layout lay = layout(after, body.span.lo, slots);
        std::string out = lay.header.empty() ? "" : " " + lay.header;
        ++indent_;
        for (std::size_t i = 0; i < clauses.size(); ++i) {
            const ast::LoopClause& c = clauses[i];
            out += slot_line(lay.slots[i], indent_,
                             std::string(c.kind == ast::LoopClauseKind::Invariant ? "invariant "
                                                                                  : "decreases ") +
                                 head(*c.expr));
        }
        --indent_;
        for (const Note& n : lay.closing) {
            out += std::string(n.blank_before ? "\n" : "") + "\n" + pad(indent_) + n.text;
        }
        return out + "\n" + std::string(4 * indent_, ' ') + block(body, false);
    }

    void binding(const ast::Stmt& s) {
        const bool is_let = s.kind == ast::StmtKind::Let;
        const ast::Ident& name =
            is_let ? ast::as<ast::LetStmt>(s).name : ast::as<ast::VarStmt>(s).name;
        const ast::Type* t = is_let ? ast::as<ast::LetStmt>(s).type : ast::as<ast::VarStmt>(s).type;
        const ast::Expr& init =
            is_let ? *ast::as<ast::LetStmt>(s).init : *ast::as<ast::VarStmt>(s).init;
        if (is_let && ast::as<ast::LetStmt>(s).is_ghost) {
            out_ += "ghost ";
        }
        out_ += is_let ? "let " : "var ";
        out_ += name.name.valid() ? text(name.name) : "_";
        if (t != nullptr) {
            out_ += ": " + type(*t);
        }
        out_ += " = " + expr(init);
    }

    // ---- Expressions: one line, minimal parentheses (rules 8 to 10)

    // How tightly an expression binds as an operand: its precedence level, or 16 for anything that
    // needs no parentheses anywhere (names, literals, calls, source parentheses).
    static int level(const ast::Expr& e) {
        if (e.kind == ExprKind::Binary) {
            return ast::op_info(ast::as<ast::BinaryExpr>(e).op).level;
        }
        if (e.kind == ExprKind::Chain) {
            return 5;
        }
        if (e.kind == ExprKind::Cast) {
            return ast::kCastLevel;
        }
        if (e.kind == ExprKind::Unary) {
            return ast::kPrefixLevel;
        }
        if (e.kind == ExprKind::Call || e.kind == ExprKind::Field || e.kind == ExprKind::Index ||
            e.kind == ExprKind::Try) {
            return ast::kPostfixLevel;
        }
        return ast::kPostfixLevel + 1;
    }

    // `if` and blocks print across lines with braces; inside an operator or as a condition they are
    // wrapped, so their extent is never in doubt.
    // A quantifier counts too: its body reaches as far as it can, so as an operand it is wrapped.
    // A match counts like an `if`.
    static bool is_braced(const ast::Expr& e) {
        return e.kind == ExprKind::If || e.kind == ExprKind::Block || e.kind == ExprKind::Quant ||
               e.kind == ExprKind::Match;
    }
    // A condition, range or match subject: braced expressions wrapped, struct literals too.
    std::string head_operand(const ast::Expr& e) {
        return is_braced(e) ? "(" + open(e) + ")" : head(e);
    }

    std::string wrapped(const ast::Expr& e, bool needs_parens) {
        return needs_parens ? "(" + expr(e) + ")" : expr(e);
    }

    // Does `child` need parentheses as the left (or right) operand of binary `op`?
    static bool binary_operand_needs_parens(ast::BinOp op, const ast::Expr& child, bool is_left) {
        if (is_braced(child)) {
            return true;
        }
        const ast::OpInfo me = ast::op_info(op);
        const int child_level = level(child);
        if (child_level < me.level) {
            return true;
        }
        if (child_level > me.level) {
            // <==> may not take a bare ==> operand, although ==> binds tighter (P0005).
            return op == ast::BinOp::Iff && child.kind == ExprKind::Binary &&
                   ast::as<ast::BinaryExpr>(child).op == ast::BinOp::Implies;
        }
        // Same level: only the side the operator associates to may stay bare.
        switch (me.assoc) {
        case Assoc::Left:
            return !is_left;
        case Assoc::Right:
            return is_left;
        case Assoc::None:
        case Assoc::Chain:
            return true; // P0005, or it would merge into a chain
        }
        return true;
    }

    // asm("template", in(reg) e, out("a0") p, clobber("cc")): operands as written.
    std::string asm_expr(const ast::AsmExpr& a) {
        std::string out = "asm(" + (a.tmpl.valid() ? text(a.tmpl) : std::string("\"\""));
        for (const ast::AsmOperand& op : a.operands) {
            out += ", " + std::string(ast::spelling(op.dir)) + "(" +
                   (op.reg.valid() ? text(op.reg) : std::string("reg")) + ")";
            if (op.value != nullptr) {
                out += " " + expr(*op.value);
            }
        }
        return out + ")";
    }

    std::string expr(const ast::Expr& e) {
        switch (e.kind) {
        case ExprKind::Int:
        case ExprKind::Str:
        case ExprKind::Byte:
            return text(ast::as<ast::LitExpr>(e).text);
        case ExprKind::Bool:
            return ast::as<ast::LitExpr>(e).value ? "true" : "false";
        case ExprKind::Name:
            return text(ast::as<ast::NameExpr>(e).name);
        case ExprKind::Result:
            return "result";
        case ExprKind::Paren:
            return "(" + open(*ast::as<ast::ParenExpr>(e).inner) + ")"; // rule 10
        case ExprKind::Block:
            return block(ast::as<ast::BlockExpr>(e));
        case ExprKind::If:
            return if_expr(ast::as<ast::IfExpr>(e));
        case ExprKind::Unary: {
            const auto& u = ast::as<ast::UnaryExpr>(e);
            const bool needs = level(*u.operand) < ast::kPrefixLevel || is_braced(*u.operand);
            const std::string op(ast::spelling(u.op));
            // Rule 9: `&mut x`; a space between two prefix operators so `& &x` never lexes as `&&`.
            const bool space = u.op == ast::UnOp::RefMut || u.operand->kind == ExprKind::Unary;
            return op + (space ? " " : "") + wrapped(*u.operand, needs);
        }
        case ExprKind::Cast: {
            const auto& c = ast::as<ast::CastExpr>(e);
            const bool needs = level(*c.value) < ast::kCastLevel || is_braced(*c.value);
            return wrapped(*c.value, needs) + " as " + type(*c.type);
        }
        case ExprKind::Binary: {
            const auto& b = ast::as<ast::BinaryExpr>(e);
            // Rule 8: ranges touch their operands (`0..n`); every other operator has spaces.
            const bool range = b.op == ast::BinOp::Range || b.op == ast::BinOp::RangeIncl;
            const std::string op = range ? std::string(ast::spelling(b.op))
                                         : " " + std::string(ast::spelling(b.op)) + " ";
            return wrapped(*b.lhs, binary_operand_needs_parens(b.op, *b.lhs, true)) + op +
                   wrapped(*b.rhs, binary_operand_needs_parens(b.op, *b.rhs, false));
        }
        case ExprKind::Chain: {
            const auto& c = ast::as<ast::ChainExpr>(e);
            const auto operand = [&](const ast::Expr& x) {
                return wrapped(x, level(x) <= 5 || is_braced(x));
            };
            std::string out = operand(*c.operands[0]);
            for (std::size_t i = 0; i < c.ops.size(); ++i) {
                out +=
                    " " + std::string(ast::spelling(c.ops[i])) + " " + operand(*c.operands[i + 1]);
            }
            return out;
        }
        case ExprKind::Call:
            return call(ast::as<ast::CallExpr>(e));
        case ExprKind::Field: {
            const auto& f = ast::as<ast::FieldExpr>(e);
            return postfix_base(*f.base) + "." + text(f.field.name);
        }
        case ExprKind::Index: {
            const auto& i = ast::as<ast::IndexExpr>(e);
            return postfix_base(*i.base) + "[" + open(*i.index) + "]";
        }
        case ExprKind::Try:
            return postfix_base(*ast::as<ast::TryExpr>(e).inner) + "?";
        case ExprKind::Array: {
            std::string out = "[";
            for (const ast::Expr* x : ast::as<ast::ArrayExpr>(e).elems) {
                out += (out.size() == 1 ? "" : ", ") + open(*x);
            }
            return out + "]";
        }
        case ExprKind::Repeat: {
            const auto& r = ast::as<ast::RepeatExpr>(e);
            return "[" + open(*r.value) + "; " + open(*r.count) + "]";
        }
        case ExprKind::Old:
            return "old(" + open(*ast::as<ast::OldExpr>(e).inner) + ")";
        case ExprKind::Quant:
            return quantifier(ast::as<ast::QuantExpr>(e));
        case ExprKind::Asm:
            return asm_expr(ast::as<ast::AsmExpr>(e));
        case ExprKind::SelfValue:
        case ExprKind::StructLit:
        case ExprKind::Match:
            return w3_expr(e);
        case ExprKind::Error:
            break;
        }
        KEEL_UNREACHABLE("fmt::print on a module with syntax errors");
    }

    std::string quantifier(const ast::QuantExpr& q) {
        std::string out = q.is_forall ? "forall " : "exists ";
        if (q.range != nullptr) {
            out += text(q.var.name) + " in " + wrapped(*q.range, is_braced(*q.range));
        } else {
            out += "(";
            for (std::size_t i = 0; i < q.typed.size(); ++i) {
                out += (i == 0 ? "" : ", ") + text(q.typed[i].name.name) + ": " +
                       type(*q.typed[i].type);
            }
            out += ")";
        }
        if (q.trigger != nullptr) {
            out += " @trigger(" + open(*q.trigger) + ")";
        }
        return out + ": " + expr(*q.body);
    }

    std::string w3_expr(const ast::Expr& e) {
        if (e.kind == ExprKind::SelfValue) {
            return "self";
        }
        if (e.kind == ExprKind::Match) {
            return match_expr(ast::as<ast::MatchExpr>(e));
        }
        const std::string lit = struct_literal(ast::as<ast::StructLitExpr>(e));
        return no_struct_ ? "(" + lit + ")" : lit; // P0003
    }

    // Rule 12: fields on one line.
    std::string struct_literal(const ast::StructLitExpr& sl) {
        std::string out = path(sl.path) + " {";
        for (std::size_t i = 0; i < sl.fields.size(); ++i) {
            out += (i == 0 ? " " : ", ") + text(sl.fields[i].name.name) + ": " +
                   open(*sl.fields[i].value);
        }
        return out + (sl.fields.empty() ? "}" : " }");
    }

    // Rule 13: one arm per line, one level in.
    std::string match_expr(const ast::MatchExpr& m) {
        std::string out = "match " + head_operand(*m.subject) + " {";
        const std::uint32_t open = find_char('{', m.subject->span.hi);
        std::vector<Span> slots;
        for (const ast::Arm& a : m.arms) {
            slots.push_back(a.span);
        }
        const Layout lay = layout(open + 1, m.span.hi > 0 ? m.span.hi - 1 : m.span.hi, slots);
        if (!lay.header.empty()) {
            out += " " + lay.header;
        }
        const bool saved = no_struct_;
        no_struct_ = false;
        ++indent_;
        for (std::size_t i = 0; i < m.arms.size(); ++i) {
            const ast::Arm& a = m.arms[i];
            std::string arm = pattern(*a.pattern);
            if (a.guard != nullptr) {
                arm += " if " + expr(*a.guard);
            }
            arm += " => " + expr(*a.body);
            out += slot_line(lay.slots[i], indent_, arm);
        }
        --indent_;
        no_struct_ = saved;
        return out + close_lines(lay, m.arms.empty());
    }

    std::string pattern(const ast::Pattern& p) {
        switch (p.kind) {
        case ast::PatternKind::Wildcard:
            return "_";
        case ast::PatternKind::Literal:
            return expr(*ast::as<ast::LiteralPattern>(p).value);
        case ast::PatternKind::Binding:
            return text(ast::as<ast::BindingPattern>(p).name.name);
        case ast::PatternKind::Path:
            return path(ast::as<ast::PathPattern>(p).path);
        case ast::PatternKind::Tuple: {
            const auto& t = ast::as<ast::TuplePattern>(p);
            std::string out = path(t.path) + "(";
            for (std::size_t i = 0; i < t.elems.size(); ++i) {
                out += (i == 0 ? "" : ", ") + pattern(*t.elems[i]);
            }
            return out + ")";
        }
        case ast::PatternKind::Struct: {
            const auto& st = ast::as<ast::StructPattern>(p);
            std::string out = path(st.path) + " {";
            for (std::size_t i = 0; i < st.fields.size(); ++i) {
                const ast::FieldPattern& f = st.fields[i];
                out += (i == 0 ? " " : ", ") + text(f.name.name);
                if (f.pattern != nullptr) {
                    out += ": " + pattern(*f.pattern);
                }
            }
            return out + (st.fields.empty() ? "}" : " }");
        }
        case ast::PatternKind::Range: { // rule 8: no spaces
            const auto& r = ast::as<ast::RangePattern>(p);
            return expr(*r.lo) + (r.inclusive ? "..=" : "..") + expr(*r.hi);
        }
        case ast::PatternKind::Error:
            break;
        }
        KEEL_UNREACHABLE("fmt::print on a module with syntax errors");
    }

    std::string postfix_base(const ast::Expr& e) {
        return wrapped(e, level(e) < ast::kPostfixLevel || is_braced(e));
    }

    std::string if_expr(const ast::IfExpr& i) {
        // A braced condition would be read as the `then` block; wrap it.
        std::string out = "if " + head_operand(*i.cond) + " " + block(*i.then);
        if (i.otherwise != nullptr) {
            out += " else " + (i.otherwise->kind == ExprKind::If
                                   ? if_expr(ast::as<ast::IfExpr>(*i.otherwise))
                                   : block(ast::as<ast::BlockExpr>(*i.otherwise)));
        }
        return out;
    }

    const Interner* names_;
    std::string_view source_;
    std::vector<Remark> remarks_; // the source's `//` comments, claimed by layout()
    std::string out_;
    std::size_t indent_ = 0;
    bool no_struct_ = false; // see head()
};
// NOLINTEND(misc-no-recursion)

// ---- Rule 18: lines of up to 100 columns (KEEL-100)

constexpr std::size_t kWidth = 100;

[[nodiscard]] std::size_t columns(std::string_view line) { // characters, not bytes
    return static_cast<std::size_t>(std::count_if(line.begin(), line.end(), [](char c) {
        return (static_cast<unsigned char>(c) & 0xC0) != 0x80;
    }));
}

[[nodiscard]] std::string trim(std::string_view t) {
    const std::size_t a = t.find_first_not_of(' ');
    if (a == std::string_view::npos) {
        return {};
    }
    const std::size_t b = t.find_last_not_of(' ');
    return std::string(t.substr(a, b - a + 1));
}

// One line, broken until each piece fits or has nothing left to break.
// NOLINTNEXTLINE(misc-no-recursion, readability-function-cognitive-complexity)
void break_line(const std::string& line, std::vector<std::string>& out) {
    Interner names;
    CollectingSink sink;
    const std::vector<lex::Token> all = lex::lex(FileId{}, line, names, sink);
    std::vector<lex::Token> toks(all.begin(), all.end() - 1); // without Eof
    if (toks.empty() || toks[0].kind == lex::Kind::Doc || !sink.reported().empty()) {
        out.push_back(line);
        return;
    }
    // An end-of-line comment stays at the end of the last piece, and does not count.
    const std::size_t code_end = toks.back().span.hi;
    const std::string code = line.substr(0, code_end);
    const std::string comment = line.substr(code_end); // " // ..." or ""
    if (columns(code) <= kWidth) {
        out.push_back(line);
        return;
    }
    const std::size_t indent = line.find_first_not_of(' ');
    const std::string in(indent, ' ');
    const std::string deeper(indent + 4, ' ');
    // Each token's depth: brackets, and `<` `>` of generics, which touch what is before them.
    std::vector<int> depth(toks.size(), 0);
    std::vector<std::size_t> match(toks.size(), toks.size()); // an opener's closer
    std::vector<std::size_t> stack;
    int angles = 0;
    for (std::size_t i = 0; i < toks.size(); ++i) {
        const lex::Kind k = toks[i].kind;
        const bool touches = i > 0 && toks[i - 1].span.hi == toks[i].span.lo;
        depth[i] = static_cast<int>(stack.size()) + angles;
        if (k == lex::Kind::LParen || k == lex::Kind::LBracket || k == lex::Kind::LBrace) {
            stack.push_back(i);
        } else if ((k == lex::Kind::RParen || k == lex::Kind::RBracket || k == lex::Kind::RBrace) &&
                   !stack.empty()) {
            match[stack.back()] = i;
            stack.pop_back();
            depth[i] = static_cast<int>(stack.size()) + angles;
        } else if (k == lex::Kind::Lt && touches) {
            ++angles;
        } else if (k == lex::Kind::Gt && touches && angles > 0) {
            --angles;
            depth[i] = static_cast<int>(stack.size()) + angles;
        } else if (k == lex::Kind::Shr && touches && angles > 0) {
            angles = std::max(0, angles - 2);
            depth[i] = static_cast<int>(stack.size()) + angles;
        }
    }
    // An item's body or rule that does not fit after its head goes on the next line, one level
    // in, when both then fit: `fn f(...) -> T =` or `law name(...):`, then the rest. (When the
    // rest does not fit there either, the lists and chains below come first; this is the last.)
    std::optional<std::size_t> head_at;
    if (lex::is_item_keyword(toks[0].kind) || toks[0].kind == lex::Kind::KwLemma) {
        const bool is_law = std::any_of(toks.begin(), toks.end(), [](const lex::Token& t) {
            return t.kind == lex::Kind::KwLaw;
        });
        for (std::size_t i = 1; i + 1 < toks.size(); ++i) {
            if (depth[i] != 0 || toks[i].kind != (is_law ? lex::Kind::Colon : lex::Kind::Eq)) {
                continue;
            }
            const std::string head = code.substr(0, toks[i].span.hi);
            const std::string rest = deeper + trim(code.substr(toks[i].span.hi));
            if (columns(head) <= kWidth && columns(rest) <= kWidth) {
                out.push_back(head);
                out.push_back(rest + comment);
                return;
            }
            if (columns(head) <= kWidth) {
                head_at = i;
            }
            break;
        }
    }
    // NOLINTNEXTLINE(misc-no-recursion): through break_line, on less each time
    const auto emit = [&](std::vector<std::string> pieces) {
        pieces.back() += comment;
        for (const std::string& p : pieces) {
            if (trim(p).size() < trim(line).size()) { // less to lay out: this ends
                break_line(p, out);
            } else {
                out.push_back(p);
            }
        }
    };
    // A chain of the loosest logical operator at the top: break after each.
    for (const lex::Kind op :
         {lex::Kind::Iff, lex::Kind::Implies, lex::Kind::OrOr, lex::Kind::AndAnd}) {
        std::vector<std::size_t> at;
        for (std::size_t i = 0; i < toks.size(); ++i) {
            if (toks[i].kind == op && depth[i] == 0 && i + 1 < toks.size()) {
                at.push_back(i);
            }
        }
        if (at.empty()) {
            continue;
        }
        std::vector<std::string> pieces;
        std::size_t from = 0;
        for (const std::size_t i : at) {
            const std::string piece = code.substr(from, toks[i].span.hi - from);
            pieces.push_back(pieces.empty() ? piece : deeper + trim(piece));
            from = toks[i].span.hi;
        }
        pieces.push_back(deeper + trim(code.substr(from)));
        emit(std::move(pieces));
        return;
    }
    // The longest list at the top: one element per line. A brace is a list only with commas.
    std::size_t best = toks.size();
    std::size_t best_len = 0;
    for (std::size_t i = 0; i < toks.size(); ++i) {
        if (depth[i] != 0 || match[i] == toks.size() || match[i] == i + 1) {
            continue;
        }
        bool commas = false;
        for (std::size_t j = i + 1; j < match[i]; ++j) {
            commas = commas || (toks[j].kind == lex::Kind::Comma && depth[j] == depth[i] + 1);
        }
        if (toks[i].kind == lex::Kind::LBrace && !commas) {
            continue;
        }
        const std::size_t len = toks[match[i]].span.lo - toks[i].span.hi;
        if (len > best_len) {
            best = i;
            best_len = len;
        }
    }
    if (best == toks.size()) {
        if (head_at) { // the rest on its own lines, broken in turn
            out.push_back(code.substr(0, toks[*head_at].span.hi));
            break_line(deeper + trim(code.substr(toks[*head_at].span.hi)) + comment, out);
            return;
        }
        out.push_back(line); // nothing to break
        return;
    }
    const std::size_t close = match[best];
    std::vector<std::string> pieces{code.substr(0, toks[best].span.hi)};
    std::size_t from = toks[best].span.hi;
    std::vector<std::string> elems;
    for (std::size_t j = best + 1; j < close; ++j) {
        if (toks[j].kind == lex::Kind::Comma && depth[j] == depth[best] + 1) {
            elems.push_back(trim(code.substr(from, toks[j].span.lo - from)));
            from = toks[j].span.hi;
        }
    }
    elems.push_back(trim(code.substr(from, toks[close].span.lo - from)));
    for (std::size_t e = 0; e < elems.size(); ++e) {
        pieces.push_back(deeper + elems[e] + (e + 1 < elems.size() ? "," : ""));
    }
    pieces.push_back(in + trim(code.substr(toks[close].span.lo)));
    emit(std::move(pieces));
}

} // namespace

std::string wrap(const std::string& text) {
    std::string out;
    std::size_t at = 0;
    while (at < text.size()) {
        const std::size_t nl = text.find('\n', at);
        const std::size_t end = nl == std::string::npos ? text.size() : nl;
        std::vector<std::string> lines;
        break_line(text.substr(at, end - at), lines);
        for (const std::string& l : lines) {
            out += l;
            out += '\n';
        }
        if (nl == std::string::npos) {
            out.pop_back(); // the text had no newline at its end
        }
        at = end + 1;
    }
    return out;
}

std::string structure(const ast::Module& module, const Interner& names) {
    std::string out;
    std::vector<bool> paren_at_depth; // ancestors on the current path that are Paren nodes
    std::size_t parens_above = 0;
    ast::walk(module, names, [&](const ast::NodeInfo& n) {
        while (paren_at_depth.size() > n.depth) {
            if (paren_at_depth.back()) {
                --parens_above;
            }
            paren_at_depth.pop_back();
        }
        const bool is_paren = n.kind == "paren";
        paren_at_depth.push_back(is_paren);
        if (is_paren) {
            ++parens_above;
            return;
        }
        const std::string_view kind = n.kind == "expr;" ? "expr" : n.kind;
        out.append(2 * (n.depth - parens_above), ' ');
        out.append(kind);
        if (!n.label.empty()) {
            out += " " + n.label;
        }
        out += '\n';
    });
    return out;
}

Formatted format(const ast::Module& module, const Interner& names, std::string_view source,
                 FileId file) {
    const std::vector<lex::Comment> comments =
        source.empty() ? std::vector<lex::Comment>{} : lex::comments(file, source);
    Printer p(names, source, comments);
    Formatted out;
    out.text = wrap(p.module(module));
    for (const auto& [lo, hi] : p.misplaced()) {
        out.misplaced.push_back({file, lo, hi});
    }
    return out;
}

std::string print(const ast::Module& module, const Interner& names, std::string_view source) {
    return format(module, names, source, FileId{}).text;
}

} // namespace keel::fmt
