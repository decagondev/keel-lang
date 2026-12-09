// keel lsp (keel-lsp(1), KEEL-102): JSON-RPC over stdio, the documents the editor holds, a front
// end on every change, and a worker that proves after a pause, cancelled by the next edit.
#include "analysis.h"
#include "keel/fmt.h"
#include "keel/lex.h"
#include "keel/lsp.h"
#include "keel/parse.h"

#include <chrono>
#include <condition_variable>
#include <iostream>
#include <map>
#include <mutex>
#include <thread>

namespace keel::lsp {

namespace {

using Clock = std::chrono::steady_clock;

constexpr auto kPause = std::chrono::milliseconds(150); // keel-lsp(1) Proving

// JSON-RPC's error codes, and the protocol's.
constexpr int kParseError = -32700;
constexpr int kInvalidRequest = -32600;
constexpr int kMethodNotFound = -32601;
constexpr int kInvalidParams = -32602;
constexpr int kServerNotInitialized = -32002;
constexpr int kRequestFailed = -32803;

struct Failure {
    int code = kRequestFailed;
    std::string message;
};

Json obj() {
    return {Json::Object{}};
}

const std::string* str_at(const Json& v, std::string_view key) {
    const Json* m = v.get(key);
    return m != nullptr ? m->string() : nullptr;
}

std::optional<std::uint32_t> uint_at(const Json& v, std::string_view key) {
    const Json* m = v.get(key);
    const std::int64_t* i = m != nullptr ? m->integer() : nullptr;
    if (i == nullptr || *i < 0 || *i > std::numeric_limits<std::uint32_t>::max()) {
        return std::nullopt;
    }
    return static_cast<std::uint32_t>(*i);
}

std::optional<Position> position_of(const Json* p) {
    if (p == nullptr) {
        return std::nullopt;
    }
    const std::optional<std::uint32_t> line = uint_at(*p, "line");
    const std::optional<std::uint32_t> ch = uint_at(*p, "character");
    if (!line || !ch) {
        return std::nullopt;
    }
    return Position{*line, *ch};
}

Json position_json(Position p) {
    return Json(Json::Object{{"line", Json(p.line)}, {"character", Json(p.character)}});
}

// An open document.
struct Doc {
    std::string uri;
    std::string text;
    std::int64_t version = 0;
};

// The state of one project: its newest front end, its newest proof, and what was published.
struct ProjectState {
    driver::Project project;
    std::uint64_t generation = 0; // one per front end run
    std::unique_ptr<Analysis> front;
    std::unique_ptr<Analysis> proven; // valid while proven_generation == generation
    std::uint64_t proven_generation = 0;
    bool has_proven = false;
    std::map<std::string, std::int64_t> proven_versions; // the open files' versions it proved
    std::set<std::string> published;                     // files whose diagnostics are not empty
    std::unique_ptr<proof::IProofCache> cache;
};

// A proving the worker owes: a snapshot of the texts it must prove.
struct Job {
    std::string key;
    std::uint64_t generation = 0;
    driver::Project project;
    std::map<std::string, std::string> texts;
    std::map<std::string, std::int64_t> versions;
    proof::IProofCache* cache = nullptr;
    Clock::time_point not_before;
};

class Server {
  public:
    Server(std::istream& in, std::ostream& out, const driver::Toolchain& tools)
        : in_(&in), out_(&out), tools_(&tools), worker_([this] { work(); }) {}
    Server(const Server&) = delete;
    Server& operator=(const Server&) = delete;
    Server(Server&&) = delete;
    Server& operator=(Server&&) = delete;
    ~Server() {
        {
            const std::lock_guard lock(mu_);
            stopping_ = true;
            if (running_cancel_ != nullptr) {
                running_cancel_->store(true);
            }
        }
        cv_.notify_all();
        worker_.join();
    }

    int run() {
        while (true) {
            const std::optional<std::string> message = read_message(*in_);
            if (!message) {
                return 1; // keel-lsp(1): input ended before `exit`
            }
            const std::lock_guard lock(mu_);
            std::string error;
            const std::optional<Json> m = parse_json(*message, &error);
            if (!m || m->object() == nullptr) {
                reply_error(Json(), kParseError, m ? "a message must be an object" : error);
                continue;
            }
            const std::string* method = str_at(*m, "method");
            const Json* id = m->get("id");
            if (method == nullptr) {
                continue; // a response, to workspace/codeLens/refresh: nothing to do
            }
            static const Json no_params = obj();
            const Json* params = m->get("params");
            const Json& p = params != nullptr ? *params : no_params;
            if (id == nullptr) {
                if (*method == "exit") {
                    return shut_down_ ? 0 : 1;
                }
                notification(*method, p);
                continue;
            }
            request(*id, *method, p);
        }
    }

  private:
    // ---- Output (mu_ held)

    void send(const Json& message) { write_message(*out_, dump(message)); }

    void reply(const Json& id, Json result) {
        send(Json(Json::Object{{"jsonrpc", "2.0"}, {"id", id}, {"result", std::move(result)}}));
    }

    void reply_error(const Json& id, int code, const std::string& message) {
        send(Json(Json::Object{
            {"jsonrpc", "2.0"},
            {"id", id},
            {"error", Json(Json::Object{{"code", Json(code)}, {"message", Json(message)}})}}));
    }

    void notify(std::string_view method, Json params) {
        send(Json(Json::Object{
            {"jsonrpc", "2.0"}, {"method", Json(method)}, {"params", std::move(params)}}));
    }

    // ---- Dispatch (mu_ held)

    void request(const Json& id, const std::string& method, const Json& p) {
        if (method == "initialize") {
            reply(id, initialize(p));
            return;
        }
        if (!initialized_) {
            reply_error(id, kServerNotInitialized, "the first request must be `initialize`");
            return;
        }
        if (shut_down_) {
            reply_error(id, kInvalidRequest, "the server was shut down");
            return;
        }
        if (method == "shutdown") {
            shut_down_ = true;
            reply(id, Json());
            return;
        }
        std::variant<Json, Failure> r = Failure{kMethodNotFound, "no method `" + method + "`"};
        if (method == "textDocument/hover") {
            r = on_hover(p);
        } else if (method == "textDocument/definition") {
            r = on_definition(p);
        } else if (method == "textDocument/formatting") {
            r = on_formatting(p);
        } else if (method == "textDocument/codeLens") {
            r = on_code_lens(p);
        } else if (method == "textDocument/prepareRename") {
            r = on_prepare_rename(p);
        } else if (method == "textDocument/rename") {
            r = on_rename(p);
        }
        if (auto* f = std::get_if<Failure>(&r)) {
            reply_error(id, f->code, f->message);
        } else {
            reply(id, std::move(std::get<Json>(r)));
        }
    }

    void notification(const std::string& method, const Json& p) {
        if (!initialized_ || shut_down_) {
            return;
        }
        if (method == "textDocument/didOpen") {
            const Json* d = p.get("textDocument");
            const std::string* uri = d != nullptr ? str_at(*d, "uri") : nullptr;
            const std::string* text = d != nullptr ? str_at(*d, "text") : nullptr;
            const Json* v = d != nullptr ? d->get("version") : nullptr;
            if (uri != nullptr && text != nullptr) {
                opened(*uri, *text, v != nullptr && v->integer() != nullptr ? *v->integer() : 0);
            }
        } else if (method == "textDocument/didChange") {
            changed(p);
        } else if (method == "textDocument/didClose") {
            const Json* d = p.get("textDocument");
            const std::string* uri = d != nullptr ? str_at(*d, "uri") : nullptr;
            if (uri != nullptr) {
                closed(*uri);
            }
        }
    }

    Json initialize(const Json& p) {
        initialized_ = true;
        const Json* caps = p.get("capabilities");
        if (caps != nullptr) {
            const Json* general = caps->get("general");
            const Json* encs = general != nullptr ? general->get("positionEncodings") : nullptr;
            if (encs != nullptr && encs->array() != nullptr) {
                for (const Json& e : *encs->array()) {
                    if (e.string() != nullptr && *e.string() == "utf-8") {
                        enc_ = Encoding::Utf8;
                    }
                }
            }
            const Json* ws = caps->get("workspace");
            const Json* lens = ws != nullptr ? ws->get("codeLens") : nullptr;
            const Json* refresh = lens != nullptr ? lens->get("refreshSupport") : nullptr;
            lens_refresh_ =
                refresh != nullptr && refresh->boolean() != nullptr && *refresh->boolean();
        }
        Json capabilities(Json::Object{
            {"positionEncoding", Json(enc_ == Encoding::Utf8 ? "utf-8" : "utf-16")},
            {"textDocumentSync",
             Json(Json::Object{{"openClose", Json(true)}, {"change", Json(1)}})},
            {"hoverProvider", Json(true)},
            {"definitionProvider", Json(true)},
            {"documentFormattingProvider", Json(true)},
            {"renameProvider", Json(Json::Object{{"prepareProvider", Json(true)}})},
            {"codeLensProvider", Json(Json::Object{{"resolveProvider", Json(false)}})},
        });
        return Json(Json::Object{
            {"capabilities", std::move(capabilities)},
            {"serverInfo",
             Json(Json::Object{{"name", "keel"}, {"version", Json(driver::version())}})}});
    }

    // ---- Documents

    void opened(const std::string& uri, const std::string& text, std::int64_t version) {
        const std::optional<std::string> path = uri_to_path(uri);
        if (!path) {
            return; // not a file: nothing keel can compile
        }
        docs_[*path] = Doc{uri, text, version};
        refresh(*path);
    }

    void changed(const Json& p) {
        const Json* d = p.get("textDocument");
        const std::string* uri = d != nullptr ? str_at(*d, "uri") : nullptr;
        const std::optional<std::string> path = uri != nullptr ? uri_to_path(*uri) : std::nullopt;
        const Json* changes = p.get("contentChanges");
        if (!path || !docs_.contains(*path) || changes == nullptr || changes->array() == nullptr) {
            return;
        }
        Doc& doc = docs_[*path];
        for (const Json& c : *changes->array()) {
            const std::string* text = str_at(c, "text");
            if (text == nullptr) {
                continue;
            }
            const Json* range = c.get("range");
            if (range == nullptr) {
                doc.text = *text;
                continue;
            }
            const LineIndex lines(doc.text);
            const std::optional<Position> a = position_of(range->get("start"));
            const std::optional<Position> b = position_of(range->get("end"));
            if (a && b) {
                const std::uint32_t lo = lines.offset(*a, enc_);
                const std::uint32_t hi = std::max(lo, lines.offset(*b, enc_));
                doc.text.replace(lo, hi - lo, *text);
            }
        }
        if (const Json* v = d->get("version"); v != nullptr && v->integer() != nullptr) {
            doc.version = *v->integer();
        }
        refresh(*path);
    }

    void closed(const std::string& uri) {
        const std::optional<std::string> path = uri_to_path(uri);
        if (!path || !docs_.contains(*path)) {
            return;
        }
        const std::string was_uri = docs_[*path].uri;
        docs_.erase(*path);
        const auto key = doc_project_.find(*path);
        if (key == doc_project_.end()) {
            publish(was_uri, Json(Json::Array{}));
            return;
        }
        ProjectState& st = projects_[key->second];
        doc_project_.erase(key);
        if (!st.project.package) { // a file alone is gone with its editor
            forget(st);
            return;
        }
        recompile(st); // the file is read from disk now
    }

    // A project no open file uses any more: its proving stopped, its diagnostics cleared.
    void forget(ProjectState& st) {
        ++st.generation;
        cancel(st.project.root.string());
        for (const std::string& f : st.published) {
            publish(uri_of(f), Json(Json::Array{}));
        }
        st.published.clear();
    }

    [[nodiscard]] std::string uri_of(const std::string& path) const {
        const auto it = docs_.find(path);
        return it != docs_.end() ? it->second.uri : path_to_uri(path);
    }

    [[nodiscard]] driver::OpenText open_text() const {
        return [this](const std::filesystem::path& p) -> const std::string* {
            const auto it = docs_.find(p.string());
            return it != docs_.end() ? &it->second.text : nullptr;
        };
    }

    // A document changed (or opened): its project compiled again.
    void refresh(const std::string& path) {
        std::variant<driver::Project, Diagnostic> found = driver::find_project(path);
        if (auto* problem = std::get_if<Diagnostic>(&found)) {
            if (const auto was = doc_project_.find(path); was != doc_project_.end()) {
                forget(projects_[was->second]); // its package is unusable until fixed
                doc_project_.erase(was);
            }
            Json d = diagnostic_json(*problem, Range0());
            publish(docs_[path].uri, Json(Json::Array{std::move(d)}));
            return;
        }
        driver::Project project = std::get<driver::Project>(std::move(found));
        const std::string key = project.root.string();
        doc_project_[path] = key;
        ProjectState& st = projects_[key];
        if (!st.cache) {
            st.cache = project.package
                           ? std::unique_ptr<proof::IProofCache>(std::make_unique<proof::DiskCache>(
                                 (project.root / ".keel" / "cache" / "proofs").string()))
                           : std::make_unique<proof::MemoryCache>();
        }
        st.project = std::move(project);
        recompile(st);
    }

    void recompile(ProjectState& st) {
        ++st.generation;
        const std::string key = st.project.root.string();
        cancel(key);
        st.front = analyze(st.project, open_text(), *tools_, nullptr);
        publish_analysis(st, *st.front);
        if (st.front->front_end_clean()) {
            schedule(st);
        } else {
            proof_status(*st.front, false, current_versions(st));
        }
    }

    [[nodiscard]] std::map<std::string, std::int64_t>
    current_versions(const ProjectState& st) const {
        std::map<std::string, std::int64_t> v;
        for (const auto& [path, key] : doc_project_) {
            if (key == st.project.root.string()) {
                v[path] = docs_.at(path).version;
            }
        }
        return v;
    }

    // ---- Diagnostics

    struct Range0 {}; // the start of the file: for a diagnostic with no place

    [[nodiscard]] Json range_json(const LineIndex& lines, std::uint32_t lo,
                                  std::uint32_t hi) const {
        return Json(Json::Object{{"start", position_json(lines.position(lo, enc_))},
                                 {"end", position_json(lines.position(hi, enc_))}});
    }

    static std::string message_of(const Diagnostic& d) {
        std::string m = d.message;
        for (const std::string& n : d.notes) {
            m += "\nnote: " + n;
        }
        if (d.help) {
            m += "\nhelp: " + *d.help;
        }
        if (!d.counterexample.empty()) {
            m += "\ncounterexample:";
            for (std::size_t i = 0; i < d.counterexample.size(); ++i) {
                m += (i == 0 ? " " : ", ") + d.counterexample[i].first + " = " +
                     d.counterexample[i].second;
            }
        }
        return m;
    }

    static int severity_of(Severity s) {
        switch (s) {
        case Severity::Error:
            return 1;
        case Severity::Warning:
            return 2;
        case Severity::Note:
            return 3;
        }
        return 1;
    }

    static Json diagnostic_json(const Diagnostic& d, Json range) {
        return Json(Json::Object{{"range", std::move(range)},
                                 {"severity", Json(severity_of(d.severity))},
                                 {"code", Json(code_name(d.code))},
                                 {"source", "keel"},
                                 {"message", Json(message_of(d))}});
    }

    [[nodiscard]] Json diagnostic_json(const Diagnostic& d, Range0 /*at*/) const {
        const LineIndex none{std::string()};
        return diagnostic_json(d, range_json(none, 0, 0));
    }

    void publish(const std::string& uri, Json diagnostics) {
        notify("textDocument/publishDiagnostics",
               Json(Json::Object{{"uri", Json(uri)}, {"diagnostics", std::move(diagnostics)}}));
    }

    // Each file's LineIndex, made when first needed.
    class Lines {
      public:
        explicit Lines(const Analysis& a) : a_(&a) {}
        const LineIndex& of(FileId f) {
            auto it = lines_.find(f);
            if (it == lines_.end()) {
                it = lines_.emplace(f, LineIndex(std::string(a_->ctx.sources.text(f)))).first;
            }
            return it->second;
        }

      private:
        const Analysis* a_;
        std::map<FileId, LineIndex> lines_;
    };

    // One diagnostic of `a`, its labels in the project's files as related information.
    [[nodiscard]] Json diagnostic_in(const Analysis& a, const Diagnostic& d, Lines& lines) const {
        Json j = d.primary && d.primary->file.valid()
                     ? diagnostic_json(
                           d, range_json(lines.of(d.primary->file), d.primary->lo, d.primary->hi))
                     : diagnostic_json(d, Range0());
        Json::Array related;
        for (const Label& l : d.labels) {
            if (!l.span.file.valid() || !own_file(a.ctx.sources.path(l.span.file))) {
                continue;
            }
            const Json loc(
                Json::Object{{"uri", Json(uri_of(std::string(a.ctx.sources.path(l.span.file))))},
                             {"range", range_json(lines.of(l.span.file), l.span.lo, l.span.hi)}});
            related.emplace_back(Json::Object{{"location", loc}, {"message", Json(l.text)}});
        }
        if (!related.empty()) {
            j.set("relatedInformation", Json(std::move(related)));
        }
        return j;
    }

    // Every own file's diagnostics in `a`, and an empty list for each that had some before.
    void publish_analysis(ProjectState& st, const Analysis& a) {
        std::map<std::string, Json::Array> by_file;
        if (!a.load_error.empty()) { // keel-lsp(1): the project's root file says why
            const Diagnostic d(Code::D0001, std::nullopt, a.load_error);
            by_file[st.project.source.string()].push_back(diagnostic_json(d, Range0()));
        }
        if (a.result == driver::PipelineResult::InternalError) {
            std::string why = "keel: internal compiler error:";
            for (const std::string& e : a.ctx.internal_errors) {
                why += " " + e;
            }
            notify("window/showMessage",
                   Json(Json::Object{{"type", Json(1)}, {"message", Json(why)}}));
        }
        Lines lines(a);
        for (const Diagnostic& d : a.ctx.diags.sorted()) {
            const bool placed = d.primary && d.primary->file.valid();
            const std::string path = placed ? std::string(a.ctx.sources.path(d.primary->file))
                                            : st.project.source.string();
            if (own_file(path)) { // not std's: no file of the editor's
                by_file[path].push_back(diagnostic_in(a, d, lines));
            }
        }
        for (const std::string& f : st.published) {
            if (!by_file.contains(f)) {
                publish(uri_of(f), Json(Json::Array{}));
            }
        }
        st.published.clear();
        for (auto& [path, list] : by_file) {
            st.published.insert(path);
            publish(uri_of(path), Json(std::move(list)));
        }
    }

    // keel/proofStatus for each open file of the project, and a code lens refresh.
    void proof_status(const Analysis& a, bool proven,
                      const std::map<std::string, std::int64_t>& versions) {
        for (const auto& [path, version] : versions) {
            const std::optional<FileId> f = a.file(path);
            if (!f) {
                continue;
            }
            const LineIndex lines(std::string(a.ctx.sources.text(*f)));
            Json::Array fns;
            for (const FnStatus& s : statuses(a, *f, proven)) {
                Json::Array codes;
                for (const std::string& c : s.codes) {
                    codes.emplace_back(c);
                }
                fns.emplace_back(Json::Object{{"name", Json(s.name)},
                                              {"line", Json(lines.position(s.span.lo, enc_).line)},
                                              {"status", Json(status_word(s.status))},
                                              {"ms", Json(s.ms)},
                                              {"codes", Json(std::move(codes))}});
            }
            notify("keel/proofStatus", Json(Json::Object{{"uri", Json(uri_of(path))},
                                                         {"version", Json(version)},
                                                         {"functions", Json(std::move(fns))}}));
        }
        if (lens_refresh_) {
            send(Json(Json::Object{{"jsonrpc", "2.0"},
                                   {"id", Json("keel-refresh-" + std::to_string(++refreshes_))},
                                   {"method", "workspace/codeLens/refresh"}}));
        }
    }

    // ---- The worker

    void cancel(const std::string& key) {
        pending_.erase(key);
        if (running_cancel_ != nullptr && running_key_ == key) {
            running_cancel_->store(true);
        }
    }

    void schedule(ProjectState& st) {
        Job job;
        job.key = st.project.root.string();
        job.generation = st.generation;
        job.project = st.project;
        job.versions = current_versions(st);
        for (const auto& [path, v] : job.versions) {
            job.texts[path] = docs_.at(path).text;
        }
        job.cache = st.cache.get();
        job.not_before = Clock::now() + kPause;
        pending_[job.key] = std::move(job);
        cv_.notify_all();
    }

    void work() {
        std::unique_lock lock(mu_);
        while (true) {
            cv_.wait(lock, [this] { return stopping_ || !pending_.empty(); });
            if (stopping_) {
                return;
            }
            auto next = pending_.begin();
            for (auto it = pending_.begin(); it != pending_.end(); ++it) {
                if (it->second.not_before < next->second.not_before) {
                    next = it;
                }
            }
            const Clock::time_point when = next->second.not_before;
            if (Clock::now() < when) {
                cv_.wait_until(lock, when); // an edit may replace it, or stop us: look again
                continue;
            }
            const Job job = std::move(next->second);
            pending_.erase(next);
            std::atomic<bool> cancelled{false};
            running_cancel_ = &cancelled;
            running_key_ = job.key;
            lock.unlock();
            std::unique_ptr<Analysis> a = prove(job, cancelled);
            lock.lock();
            running_cancel_ = nullptr;
            running_key_.clear();
            if (stopping_) {
                return;
            }
            const auto st = projects_.find(job.key);
            if (cancelled.load() || a->ctx.report.cancelled || st == projects_.end() ||
                st->second.generation != job.generation) {
                continue; // an edit made it useless; the edit scheduled another
            }
            publish_analysis(st->second, *a);
            proof_status(*a, true, job.versions);
            st->second.proven = std::move(a);
            st->second.proven_generation = job.generation;
            st->second.has_proven = true;
            st->second.proven_versions = job.versions;
        }
    }

    [[nodiscard]] std::unique_ptr<Analysis> prove(const Job& job,
                                                  const std::atomic<bool>& cancelled) const {
        proof::Options options = job.project.proof;
        options.cache = job.cache;
        options.solver_id = driver::solver_for(job.project.solver, *tools_).id;
        options.cancel = &cancelled;
        const driver::OpenText texts =
            [&job](const std::filesystem::path& p) -> const std::string* {
            const auto it = job.texts.find(p.string());
            return it != job.texts.end() ? &it->second : nullptr;
        };
        return analyze(job.project, texts, *tools_, &options);
    }

    // ---- Requests on a document

    struct Target {
        ProjectState* state = nullptr;
        const Analysis* analysis = nullptr;
        FileId file;
        std::uint32_t offset = 0;
        const Doc* doc = nullptr;
    };

    // The document `p` names, its project's newest front end, and the position in it.
    std::variant<Target, Failure> target(const Json& p, bool needs_position) {
        const Json* d = p.get("textDocument");
        const std::string* uri = d != nullptr ? str_at(*d, "uri") : nullptr;
        const std::optional<std::string> path = uri != nullptr ? uri_to_path(*uri) : std::nullopt;
        if (!path || !docs_.contains(*path)) {
            return Failure{kInvalidParams, "the document is not open"};
        }
        Target t;
        t.doc = &docs_.at(*path);
        const auto key = doc_project_.find(*path);
        if (key == doc_project_.end()) {
            return Failure{kRequestFailed, "the document's package has a bad keel.toml"};
        }
        t.state = &projects_[key->second];
        t.analysis = t.state->front.get();
        const std::optional<FileId> f =
            t.analysis != nullptr ? t.analysis->file(*path) : std::nullopt;
        if (!f) {
            return Failure{kRequestFailed, "the document was not compiled"};
        }
        t.file = *f;
        if (needs_position) {
            const std::optional<Position> pos = position_of(p.get("position"));
            if (!pos) {
                return Failure{kInvalidParams, "no position"};
            }
            t.offset = LineIndex(t.doc->text).offset(*pos, enc_);
        }
        return t;
    }

    [[nodiscard]] Json location(const Analysis& a, Span s) const {
        const std::string path(a.ctx.sources.path(s.file));
        const LineIndex lines(std::string(a.ctx.sources.text(s.file)));
        return Json(
            Json::Object{{"uri", Json(uri_of(path))}, {"range", range_json(lines, s.lo, s.hi)}});
    }

    std::variant<Json, Failure> on_hover(const Json& p) {
        auto t = target(p, true);
        if (auto* f = std::get_if<Failure>(&t)) {
            return *f;
        }
        const Target& at = std::get<Target>(t);
        const Occurrence* o = at.analysis->at(at.file, at.offset);
        if (o == nullptr) {
            return Json();
        }
        const LineIndex lines(at.doc->text);
        return Json(Json::Object{
            {"contents", Json(Json::Object{{"kind", "markdown"},
                                           {"value", Json(hover(*at.analysis, o->def))}})},
            {"range", range_json(lines, o->span.lo, o->span.hi)}});
    }

    std::variant<Json, Failure> on_definition(const Json& p) {
        auto t = target(p, true);
        if (auto* f = std::get_if<Failure>(&t)) {
            return *f;
        }
        const Target& at = std::get<Target>(t);
        const Occurrence* o = at.analysis->at(at.file, at.offset);
        const std::optional<Span> s =
            o != nullptr ? definition(*at.analysis, o->def) : std::nullopt;
        return s ? location(*at.analysis, *s) : Json();
    }

    std::variant<Json, Failure> on_code_lens(const Json& p) {
        auto t = target(p, false);
        if (auto* f = std::get_if<Failure>(&t)) {
            return *f;
        }
        const Target& at = std::get<Target>(t);
        const ProjectState& st = *at.state;
        const bool fresh = st.has_proven && st.proven_generation == st.generation;
        const Analysis& a = fresh ? *st.proven : *at.analysis;
        const std::optional<FileId> file =
            a.file(std::string(at.analysis->ctx.sources.path(at.file)));
        Json::Array lenses;
        if (!file) {
            return Json(std::move(lenses));
        }
        const LineIndex lines(std::string(a.ctx.sources.text(*file)));
        for (const FnStatus& s : statuses(a, *file, fresh)) {
            const Position start{lines.position(s.span.lo, enc_).line, 0};
            const Json range(
                Json::Object{{"start", position_json(start)}, {"end", position_json(start)}});
            lenses.emplace_back(Json::Object{
                {"range", range},
                {"command", Json(Json::Object{{"title", Json(lens_title(s))}, {"command", ""}})}});
        }
        return Json(std::move(lenses));
    }

    std::variant<Json, Failure> on_formatting(const Json& p) {
        auto t = target(p, false);
        if (auto* f = std::get_if<Failure>(&t)) {
            return *f;
        }
        const std::string& text = std::get<Target>(t).doc->text;
        SourceMap sources;
        const FileId file = sources.add("doc", text);
        Interner names;
        Arena arena;
        CollectingSink sink;
        const std::vector<lex::Token> tokens = lex::lex(file, sources.text(file), names, sink);
        const ast::Module& m = parse::parse(file, tokens, names, arena, sink);
        if (sink.error_count() != 0) {
            return Failure{kRequestFailed, "keel fmt: the file has a syntax error"};
        }
        const fmt::Formatted out = fmt::format(m, names, sources.text(file), file);
        if (!out.misplaced.empty()) {
            const LineCol at = sources.line_col(file, out.misplaced.front().lo);
            return Failure{kRequestFailed, "keel fmt: F0001: no place for the comment at line " +
                                               std::to_string(at.line)};
        }
        Json::Array edits;
        if (out.text != text) {
            const LineIndex lines(text);
            edits.emplace_back(Json::Object{
                {"range", range_json(lines, 0, static_cast<std::uint32_t>(text.size()))},
                {"newText", Json(out.text)}});
        }
        return Json(std::move(edits));
    }

    std::variant<Json, Failure> on_prepare_rename(const Json& p) {
        auto t = target(p, true);
        if (auto* f = std::get_if<Failure>(&t)) {
            return *f;
        }
        const Target& at = std::get<Target>(t);
        const Occurrence* o = at.analysis->at(at.file, at.offset);
        if (o == nullptr) {
            return Failure{kRequestFailed, "there is no name here to rename"};
        }
        if (const std::optional<std::string> why = cannot_rename(*at.analysis, o->def)) {
            return Failure{kRequestFailed, *why};
        }
        const LineIndex lines(at.doc->text);
        return Json(
            Json::Object{{"range", range_json(lines, o->span.lo, o->span.hi)},
                         {"placeholder", Json(at.doc->text.substr(o->span.lo, o->span.len()))}});
    }

    std::variant<Json, Failure> on_rename(const Json& p) {
        auto t = target(p, true);
        if (auto* f = std::get_if<Failure>(&t)) {
            return *f;
        }
        const Target& at = std::get<Target>(t);
        const std::string* name = str_at(p, "newName");
        if (name == nullptr) {
            return Failure{kInvalidParams, "no newName"};
        }
        const Occurrence* o = at.analysis->at(at.file, at.offset);
        if (o == nullptr) {
            return Failure{kRequestFailed, "there is no name here to rename"};
        }
        auto r = rename(*at.analysis, o->def, *name, at.state->project, open_text(), *tools_);
        if (auto* why = std::get_if<std::string>(&r)) {
            return Failure{kRequestFailed, *why};
        }
        Json changes = obj();
        for (const auto& [path, edits] : std::get<FileEdits>(r)) {
            const std::optional<FileId> f = at.analysis->file(path);
            if (!f) {
                continue; // rename's edits are in files it compiled
            }
            const LineIndex lines(std::string(at.analysis->ctx.sources.text(*f)));
            Json::Array list;
            for (const Edit& e : edits) {
                list.emplace_back(Json::Object{{"range", range_json(lines, e.lo, e.hi)},
                                               {"newText", Json(e.text)}});
            }
            changes.set(uri_of(path), Json(std::move(list)));
        }
        return Json(Json::Object{{"changes", std::move(changes)}});
    }

    std::istream* in_;
    std::ostream* out_;
    const driver::Toolchain* tools_;

    std::mutex mu_; // everything below, and writing to out_
    std::condition_variable cv_;
    bool initialized_ = false;
    bool shut_down_ = false;
    bool stopping_ = false;
    bool lens_refresh_ = false;
    std::uint64_t refreshes_ = 0;
    Encoding enc_ = Encoding::Utf16;
    std::map<std::string, Doc> docs_;                // by absolute path
    std::map<std::string, std::string> doc_project_; // an open file's project, by its root
    std::map<std::string, ProjectState> projects_;   // by root; never erased while serving
    std::map<std::string, Job> pending_;             // by project root
    std::atomic<bool>* running_cancel_ = nullptr;
    std::string running_key_;
    std::thread worker_; // last: it starts once the rest is built
};

} // namespace

int serve(std::istream& in, std::ostream& out, const driver::Toolchain& tools) {
    Server server(in, out, tools);
    return server.run();
}

} // namespace keel::lsp
