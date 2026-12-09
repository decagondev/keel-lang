// Includes its own public header first, which proves the header is self-contained.
#include "keel/proof.h"

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <optional>
#include <set>
#include <string>
#include <utility>

namespace keel::proof {

namespace {

Code code_of(vc::Kind k) {
    switch (k) {
    case vc::Kind::Precondition:
        return Code::V0001;
    case vc::Kind::Postcondition:
        return Code::V0002;
    case vc::Kind::Overflow:
        return Code::V0003;
    case vc::Kind::Bounds:
        return Code::V0004;
    case vc::Kind::InvariantEntry:
        return Code::V0005;
    case vc::Kind::InvariantKept:
        return Code::V0006;
    case vc::Kind::Termination:
        return Code::V0007;
    case vc::Kind::Assertion:
        return Code::V0008;
    case vc::Kind::DivisionByZero:
        return Code::V0009;
    case vc::Kind::Cast:
        return Code::V0010;
    case vc::Kind::Unsupported:
        return Code::V0011;
    case vc::Kind::Law:
        return Code::V0013;
    case vc::Kind::TraitLaw:
        return Code::T0020;
    case vc::Kind::TypeInvariant:
        return Code::V0012;
    case vc::Kind::Unreachable:
        return Code::V0014;
    case vc::Kind::Shift:
        return Code::V0015;
    case vc::Kind::Boundary:
        return Code::V0016;
    }
    return Code::V0011;
}

// One concrete next step per kind (keel-errors(7) Fix).
std::string help_for(vc::Kind k) {
    switch (k) {
    case vc::Kind::Precondition:
        return "establish it before the call, or require it yourself";
    case vc::Kind::Postcondition:
        return "check the counterexample's path: fix the code, or the contract";
    case vc::Kind::Overflow:
        return "add a `requires` that bounds the operands, widen the type, or use a wrapping "
               "operator (`+%`) if wrapping is meant";
    case vc::Kind::Bounds:
        return "add the bound to a `requires` or a loop invariant (`i < a.len`)";
    case vc::Kind::InvariantEntry:
        return "fix the initialization before the loop, or weaken the invariant";
    case vc::Kind::InvariantKept:
        return "strengthen the invariant with the facts the body relies on";
    case vc::Kind::Termination:
        return "give a `decreases` that is >= 0 and shrinks every time (keel-functions(7) "
               "TERMINATION)";
    case vc::Kind::Assertion:
        return "add the facts it needs before it";
    case vc::Kind::DivisionByZero:
        return "add `requires d != 0`, or check the divisor first";
    case vc::Kind::Cast:
        return "prove the value fits, or use `num.trunc` to cut it";
    case vc::Kind::Shift:
        return "bound the shift amount";
    case vc::Kind::Boundary:
        return "slice where str.find found an ASCII byte, step by str.char_len, or slice "
               "str.bytes(s) for the bytes alone (std.str(3))";
    case vc::Kind::Unsupported:
        return "see keel-proving(7) for what each wave proves";
    case vc::Kind::Law:
        return "the counterexample breaks the rule: fix the code it describes, or the law";
    case vc::Kind::TraitLaw:
        return "the counterexample breaks the law with this impl's methods: fix them, or the "
               "trait's law (keel-generics(7) TRAITS)";
    case vc::Kind::TypeInvariant:
        return "establish it before the value flows on: check first, or require it of the caller";
    case vc::Kind::Unreachable:
        return "the counterexample reaches it: handle that case, or require it away";
    }
    return "";
}

std::string what_failed(vc::Kind k) {
    switch (k) {
    case vc::Kind::Precondition:
        return "this call's precondition";
    case vc::Kind::Postcondition:
        return "this ensures";
    case vc::Kind::Assertion:
        return "this assert";
    case vc::Kind::Bounds:
        return "may be out of bounds";
    case vc::Kind::InvariantEntry:
        return "may be false before the first iteration";
    case vc::Kind::InvariantKept:
        return "may be false after an iteration";
    case vc::Kind::Termination:
        return "may not shrink, or may be negative";
    case vc::Kind::Overflow:
    case vc::Kind::DivisionByZero:
    case vc::Kind::Cast:
    case vc::Kind::Shift:
    case vc::Kind::Unsupported:
    case vc::Kind::TypeInvariant:
        return "";
    case vc::Kind::Boundary:
        return "this may be inside a character";
    case vc::Kind::Law:
        return "this law";
    case vc::Kind::TraitLaw:
        return "";
    case vc::Kind::Unreachable:
        return "reachable";
    }
    return "";
}

// A str in a counterexample: a Keel literal of the bytes probed, printable ASCII as itself and
// any other byte as `\xHH`, then `...` when there are more: "a=\xC3\xA9...".
std::string render_str(const vc::SourceVar& v, const logic::Assignment& model, std::size_t n) {
    static constexpr std::string_view kHex = "0123456789ABCDEF";
    std::string out = "\"";
    for (std::size_t k = 0; k < n && k < v.elems.size(); ++k) {
        const auto x = model.find(v.elems[k]);
        if (x == model.end() || x->second.number < 0 || x->second.number > 255) {
            out += "?";
            continue;
        }
        const auto b = static_cast<unsigned>(x->second.number);
        if (b == '"' || b == '\\') {
            out += '\\';
            out += static_cast<char>(b);
        } else if (b >= 0x20 && b < 0x7F) {
            out += static_cast<char>(b);
        } else {
            out += "\\x";
            out += kHex[b >> 4U];
            out += kHex[b & 15U];
        }
    }
    return out + (n > v.elems.size() ? "...\"" : "\"");
}

// An array or slice in a counterexample: `[3, 5]`, `[1, 2, ...]` past the elements probed, or
// `<n elements>` for nested ones (their elements are not probed).
std::optional<std::string> render_sequence(const vc::SourceVar& v, const logic::Assignment& model,
                                           const hir::Module& m) {
    const auto len = model.find(v.len);
    if (len == model.end() || len->second.number < 0) {
        return std::nullopt;
    }
    hir::TypeId t = v.type;
    while (m.types[t].kind == hir::TypeKind::Ref) {
        t = m.types[t].params[0];
    }
    const auto n = static_cast<std::size_t>(len->second.number);
    if (m.types[t].kind == hir::TypeKind::Str) {
        return render_str(v, model, n); // KEEL-093
    }
    const hir::TypeId elem = m.types[t].params[0];
    if (v.elems.empty() && n > 0) {
        return "<" + std::to_string(n) + " elements>";
    }
    std::string out = "[";
    for (std::size_t k = 0; k < n && k < v.elems.size(); ++k) {
        const auto x = model.find(v.elems[k]);
        out += (k == 0 ? "" : ", ") +
               (x == model.end() ? std::string("?") : render(x->second, m, elem));
    }
    if (n > v.elems.size()) {
        out += ", ...";
    }
    return out + "]";
}

// A struct or enum in a counterexample: `P { x: 1, y: 2 }`, `Some(3)`, `None` (KEEL-040).
std::string render_part(const vc::SourceVar::Part& p, const logic::Assignment& model,
                        const hir::Module& m) {
    const auto x = p.logic.empty() ? model.end() : model.find(p.logic);
    return x == model.end() ? std::string("..") : render(x->second, m, p.type);
}
std::optional<std::string> render_adt(const vc::SourceVar& v, const logic::Assignment& model,
                                      const hir::Module& m) {
    if (!v.shape.empty()) {
        std::string out = v.shape + " {";
        for (std::size_t i = 0; i < v.fields.size(); ++i) {
            out += (i == 0 ? " " : ", ") + v.fields[i].label + ": " +
                   render_part(v.fields[i], model, m);
        }
        return out + (v.fields.empty() ? "}" : " }");
    }
    const auto tag = model.find(v.tag);
    if (tag == model.end() || tag->second.number < 0 ||
        tag->second.number >= static_cast<logic::Int128>(v.variants.size())) {
        return std::nullopt;
    }
    const auto k = static_cast<std::size_t>(tag->second.number);
    std::string out = v.variants[k];
    if (v.payloads[k].empty()) {
        return out;
    }
    out += "(";
    for (std::size_t j = 0; j < v.payloads[k].size(); ++j) {
        out += (j == 0 ? "" : ", ") + render_part(v.payloads[k][j], model, m);
    }
    return out + ")";
}

// A source variable's value in the model, as Keel writes it; none when the model omits it.
std::optional<std::string> render_var(const vc::SourceVar& v, const logic::Assignment& model,
                                      const hir::Module& m) {
    if (!v.shape.empty() || !v.tag.empty()) {
        return render_adt(v, model, m);
    }
    if (!v.len.empty()) {
        return render_sequence(v, model, m);
    }
    const auto it = model.find(v.logic);
    if (it == model.end()) {
        return std::nullopt;
    }
    return render(it->second, m, v.type);
}

Diagnostic failure(const vc::Obligation& o, const smt::SolverResult* r, const hir::Module& m) {
    if (o.kind == vc::Kind::Unsupported) {
        return Diagnostic(Code::V0011, o.span, "not proved: " + o.detail)
            .with_help(help_for(o.kind));
    }
    if (r != nullptr && r->verdict == smt::Verdict::Unknown) {
        return Diagnostic(Code::V0011, o.span, std::string(code_title(Code::V0011)))
            .with_note("the solver said: " + r->reason + ", while proving " +
                       std::string(code_title(code_of(o.kind))))
            .with_help("see keel-proving(7): split the function, or add asserts");
    }
    const Code code = code_of(o.kind);
    const std::string label = o.detail.empty() ? what_failed(o.kind) : o.detail;
    Diagnostic d(code, o.span, std::string(code_title(code)));
    d.with_label(o.span, label.empty() ? "not proven" : label);
    if (o.related) {
        const std::string fallback =
            o.kind == vc::Kind::Postcondition ? "on this return" : "the requires";
        d.with_label(*o.related, o.related_label.empty() ? fallback : o.related_label);
    }
    if (r != nullptr && r->model) {
        for (const vc::SourceVar& v : o.vars) {
            if (const auto shown = render_var(v, *r->model, m)) {
                d.with_counterexample(v.name, *shown);
            }
        }
    }
    d.with_help(help_for(o.kind));
    return d;
}

} // namespace

std::string render(const logic::Value& value, const hir::Module& module, hir::TypeId type) {
    if (value.sort == logic::Sort::Bool) {
        return value.truth ? "true" : "false";
    }
    // a bit-vector's bits are unsigned: a signed type's value is their two's complement
    // (keel-proving(7) BIT-VECTOR PROOFS)
    if (value.sort == logic::Sort::Bv && type.valid() &&
        module.types[type].kind == hir::TypeKind::Int) {
        const hir::IntInfo info = hir::int_info(module.types[type].int_kind);
        const logic::Int128 top = logic::Int128{1} << (info.bits - 1);
        if (info.is_signed && value.number >= top) {
            return logic::to_string(value.number - (top << 1));
        }
    }
    return logic::to_string(value.number);
}

Code code_for(vc::Kind k) noexcept {
    return code_of(k);
}

std::string_view status_name(Status s) noexcept {
    switch (s) {
    case Status::Proven:
        return "proven";
    case Status::Cached:
        return "proven (cached)";
    case Status::Failed:
        return "failed";
    case Status::Unknown:
        return "unknown";
    case Status::Unsupported:
        return "not supported yet";
    case Status::Skipped:
        return "not tried";
    }
    return "?";
}

// ---- The proof cache

bool MemoryCache::has(const std::string& key) {
    const std::lock_guard<std::mutex> lock(mutex_);
    return keys_.contains(key);
}

void MemoryCache::put(const std::string& key) {
    const std::lock_guard<std::mutex> lock(mutex_);
    keys_.insert(key);
}

namespace {

std::filesystem::path entry(const std::string& dir, const std::string& key) {
    return std::filesystem::path(dir) / key.substr(0, 2) / key;
}

} // namespace

bool DiskCache::has(const std::string& key) {
    std::error_code ec;
    return std::filesystem::is_regular_file(entry(dir_, key), ec);
}

void DiskCache::put(const std::string& key) {
    const std::filesystem::path to = entry(dir_, key);
    std::error_code ec;
    std::filesystem::create_directories(to.parent_path(), ec);
    if (ec) {
        return; // no cache: the proof stands, it is just not remembered
    }
    // An entry is an empty file: creating it is writing it whole, so a concurrent reader sees it
    // or does not, and two writers of one key make the same file.
    const std::ofstream out(to, std::ios::binary | std::ios::app);
}

std::string cache_key(const logic::Query& query, std::string_view solver_id) {
    logic::Logic table; // the normal form's own terms: one table per key, so per worker
    const logic::Query normal = logic::normalize(table, query);
    std::string text = "keel-proof-cache 1\n";
    text += solver_id;
    text += "\n";
    text += logic::to_smtlib(normal);
    return sha256_hex(text);
}

std::size_t size_of(const logic::Query& query) {
    std::set<logic::Term> seen;
    std::vector<logic::Term> todo(query.assumptions.begin(), query.assumptions.end());
    if (query.goal != nullptr) {
        todo.push_back(query.goal);
    }
    while (!todo.empty()) {
        const logic::Term t = todo.back();
        todo.pop_back();
        if (seen.insert(t).second) {
            todo.insert(todo.end(), t->kids.begin(), t->kids.end());
        }
    }
    return seen.size();
}

namespace {

// The order the obligations are tried in: smallest query first, ties by position.
std::vector<std::size_t> smallest_first(const std::vector<vc::Obligation>& items) {
    std::vector<std::size_t> order(items.size());
    std::vector<std::size_t> sizes(items.size());
    for (std::size_t i = 0; i < items.size(); ++i) {
        order[i] = i;
        sizes[i] = items[i].kind == vc::Kind::Unsupported ? 0 : size_of(items[i].query);
    }
    std::stable_sort(order.begin(), order.end(),
                     [&](std::size_t a, std::size_t b) { return sizes[a] < sizes[b]; });
    return order;
}

// The report, in obligation order. Everything after `stop` (the first failure in order, with
// fail_fast; else past the end) counts as skipped.
Report assemble(const std::vector<vc::Obligation>& items,
                const std::vector<std::optional<smt::SolverResult>>& results,
                const std::vector<char>& ran, const std::vector<char>& hit, std::size_t stop,
                bool cancelled, const hir::Module& module) {
    Report report;
    report.cancelled = cancelled;
    report.outcomes.resize(items.size());
    for (std::size_t i = 0; i < items.size(); ++i) {
        Outcome& out = report.outcomes[i];
        if (i > stop || (cancelled && ran[i] == 0)) {
            ++report.skipped; // after the first failure in order, or cancelled: never tried
            continue;
        }
        KEEL_ASSERT(ran[i] != 0, "an obligation before the first failure was not run");
        const vc::Obligation& o = items[i];
        if (o.kind == vc::Kind::Unsupported) {
            report.diagnostics.push_back(failure(o, nullptr, module));
            ++report.failed;
            out.status = Status::Unsupported;
            continue;
        }
        const smt::SolverResult& r = *results[i];
        if (hit[i] != 0) {
            ++report.proven;
            ++report.cached;
            out.status = Status::Cached;
            continue;
        }
        out.time = r.time;
        if (r.verdict == smt::Verdict::Valid) {
            ++report.proven;
            out.status = Status::Proven;
        } else {
            report.diagnostics.push_back(failure(o, &r, module));
            ++report.failed;
            out.status = r.verdict == smt::Verdict::Invalid ? Status::Failed : Status::Unknown;
        }
    }
    return report;
}

} // namespace

namespace {

// What one worker keeps: its solvers, made in its own thread on first need.
struct Worker {
    std::unique_ptr<smt::ISolver> solver;
    std::unique_ptr<smt::ISolver> second; // Options::cross
};

// What happened to one obligation beyond its verdict.
struct Extra {
    std::vector<smt::SolverResult> seeds;    // Options::stability: under seeds 1, 2, ...
    std::optional<smt::SolverResult> second; // Options::cross
};

// One obligation, on one worker: from the cache if it knows it, else with the worker's solver.
// True when it is not proven.
bool prove_one(const vc::Obligation& o, const Options& options, const SolverFactory& make,
               Worker& w, std::optional<smt::SolverResult>& result, char& hit, Extra& extra) {
    if (o.kind == vc::Kind::Unsupported) {
        return true;
    }
    // keel-prove(1): --stability neither reads nor writes the cache; --cross only writes it
    const bool use_cache = options.cache != nullptr && options.stability == 0;
    const bool read_cache = use_cache && !options.cross;
    std::string key;
    if (use_cache) {
        key = cache_key(o.query, options.solver_id);
    }
    if (read_cache && options.cache->has(key)) {
        result = smt::SolverResult{};
        result->verdict = smt::Verdict::Valid;
        hit = 1;
        return false; // proven before: no solver needed
    }
    if (!w.solver) {
        w.solver = make();
    }
    result = w.solver->check(o.query, options.limits);
    for (unsigned seed = 1; seed <= options.stability; ++seed) {
        smt::Limits limits = options.limits;
        limits.seed = seed;
        extra.seeds.push_back(w.solver->check(o.query, limits));
    }
    if (options.cross) {
        if (!w.second) {
            w.second = options.cross();
        }
        extra.second = w.second->check(o.query, options.limits);
    }
    const bool failed = result->verdict != smt::Verdict::Valid;
    if (!failed && use_cache) {
        options.cache->put(key); // only proofs are remembered
    }
    return failed;
}

// How a seed's run ended, for W0100's note: "unknown", "timeout", "refuted".
std::string ending(const smt::SolverResult& r) {
    if (r.verdict == smt::Verdict::Invalid) {
        return "refuted";
    }
    return r.reason == "timeout" ? "timeout" : "unknown";
}

// keel-prove(1) STABILITY: W0100 when the verdict is not the same under every seed.
std::optional<Diagnostic> flaky(const vc::Obligation& o, const smt::SolverResult& first,
                                const std::vector<smt::SolverResult>& seeds) {
    std::vector<const smt::SolverResult*> all{&first};
    for (const smt::SolverResult& r : seeds) {
        all.push_back(&r);
    }
    const bool same = std::all_of(all.begin(), all.end(), [&](const smt::SolverResult* r) {
        return r->verdict == first.verdict;
    });
    if (same) {
        return std::nullopt;
    }
    std::string proven;
    std::string not_proven;
    std::size_t count = 0;
    for (std::size_t seed = 0; seed < all.size(); ++seed) {
        if (all[seed]->verdict == smt::Verdict::Valid) {
            proven += (count++ == 0 ? "" : ", ") + std::to_string(seed);
        } else {
            not_proven += (not_proven.empty() ? "" : ", ") + std::to_string(seed) + " (" +
                          ending(*all[seed]) + ")";
        }
    }
    std::string note;
    if (!proven.empty()) {
        note = "proven under seed" + std::string(count == 1 ? " " : "s ") + proven + "; ";
    }
    note += "not proven under " + not_proven;
    Diagnostic d(Code::W0100, o.span, std::string(code_title(Code::W0100)));
    d.with_label(o.span, "proven under " + std::to_string(count) + " of " +
                             std::to_string(all.size()) + " seeds");
    d.with_note(note);
    d.with_help("treat it as V0011: split the function, add `assert` steps or a lemma until it "
                "is stable");
    return d;
}

// keel-prove(1) STABILITY: the W0100s, each after its obligation's own diagnostic.
void add_flaky(Report& report, const std::vector<vc::Obligation>& items,
               const std::vector<std::optional<smt::SolverResult>>& results,
               const std::vector<Extra>& extra, std::size_t stop) {
    std::vector<Diagnostic> merged;
    std::size_t next = 0;
    for (std::size_t i = 0; i < items.size(); ++i) {
        const Status s = report.outcomes[i].status;
        if (s == Status::Failed || s == Status::Unknown || s == Status::Unsupported) {
            merged.push_back(std::move(report.diagnostics[next++]));
        }
        const std::optional<smt::SolverResult>& first = results[i];
        if (i > stop || !first.has_value() || extra[i].seeds.empty()) {
            continue;
        }
        if (std::optional<Diagnostic> w = flaky(items[i], first.value(), extra[i].seeds)) {
            merged.push_back(std::move(w).value());
            ++report.flaky;
        }
    }
    report.diagnostics = std::move(merged);
}

// A verdict, as a disagreement shows it: "proven", "refuted, with a = 4, b = 1".
std::string verdict_text(const vc::Obligation& o, const smt::SolverResult& r,
                         const hir::Module& m) {
    if (r.verdict == smt::Verdict::Valid) {
        return "proven";
    }
    std::string out = "refuted";
    if (r.model) {
        std::string sep = ", with ";
        for (const vc::SourceVar& v : o.vars) {
            if (const auto shown = render_var(v, *r.model, m)) {
                out += sep + v.name + " = " + *shown;
                sep = ", ";
            }
        }
    }
    return out;
}

// keel-prove(1) CROSS-CHECKING: how the solvers agreed on the obligations both were given.
CrossCheck compare(const std::vector<vc::Obligation>& items,
                   const std::vector<std::optional<smt::SolverResult>>& results,
                   const std::vector<Extra>& extra, const std::vector<Worker>& workers,
                   const hir::Module& module) {
    CrossCheck c;
    for (const Worker& w : workers) {
        if (w.solver && c.first.empty()) {
            c.first = w.solver->name();
        }
        if (w.second && c.second.empty()) {
            c.second = w.second->name();
            c.second_version = w.second->version();
        }
    }
    for (std::size_t i = 0; i < items.size(); ++i) {
        const std::optional<smt::SolverResult>& first = results[i];
        const std::optional<smt::SolverResult>& second = extra[i].second;
        if (!first.has_value() || !second.has_value()) {
            continue; // not run, from the cache, or with no query
        }
        const smt::SolverResult& a = first.value();
        const smt::SolverResult& b = second.value();
        ++c.checked;
        const bool a_decided = a.verdict != smt::Verdict::Unknown;
        const bool b_decided = b.verdict != smt::Verdict::Unknown;
        c.undecided_first += a_decided ? 0 : 1;
        c.undecided_second += b_decided ? 0 : 1;
        if (a_decided && b_decided) {
            if (a.verdict == b.verdict) {
                ++c.agree;
            } else {
                c.disagreements.push_back({.obligation = i,
                                           .first = verdict_text(items[i], a, module),
                                           .second = verdict_text(items[i], b, module)});
            }
        }
    }
    return c;
}

} // namespace

Report prove(const vc::Obligations& obligations, const SolverFactory& make,
             const hir::Module& module, const Options& options) {
    const std::vector<vc::Obligation>& items = obligations.items;
    const std::size_t n = items.size();
    const std::vector<std::size_t> order = smallest_first(items);
    // results[i]: empty while not run (or skipped), else the obligation's outcome.
    std::vector<std::optional<smt::SolverResult>> results(n);
    std::vector<Extra> extra(n);
    std::vector<char> ran(n, 0);
    std::vector<char> hit(n, 0); // proven by the cache
    // With fail_fast: the position of the earliest failure found so far. An obligation after it
    // is not started; one before it still runs, since it might fail earlier still.
    std::atomic<std::size_t> first_failure{n};
    const ThreadPool pool(options.jobs == 0 ? ThreadPool::hardware() : options.jobs);
    std::vector<Worker> workers(pool.size());
    pool.run(n, [&](unsigned worker, std::size_t k) {
        const std::size_t i = order[k];
        if (options.fail_fast && i > first_failure.load()) {
            return;
        }
        if (options.cancel != nullptr && options.cancel->load()) {
            return; // keel-lsp(1): an edit made this run useless
        }
        const bool failed =
            prove_one(items[i], options, make, workers[worker], results[i], hit[i], extra[i]);
        ran[i] = 1;
        if (failed && options.fail_fast) {
            std::size_t seen = first_failure.load();
            while (i < seen && !first_failure.compare_exchange_weak(seen, i)) {
            }
        }
    });
    const bool cancelled = options.cancel != nullptr && options.cancel->load() &&
                           std::find(ran.begin(), ran.end(), 0) != ran.end();
    const std::size_t stop = options.fail_fast ? first_failure.load() : n;
    Report report = assemble(items, results, ran, hit, stop, cancelled, module);
    if (options.stability != 0) {
        add_flaky(report, items, results, extra, stop);
    }
    if (options.cross) {
        report.cross = compare(items, results, extra, workers, module);
    }
    return report;
}

} // namespace keel::proof
