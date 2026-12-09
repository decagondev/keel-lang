// ktest: directive-driven regression and smoke test runner. Specification: manual/ktest.1.md.
// Repository tool, not part of the compiler: POSIX only (Linux, macOS), uses exceptions freely.
#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <optional>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>

namespace fs = std::filesystem;

namespace {

// ------------------------------------------------------------------------------------------ model

struct ExpectCode {
    std::string code;
    std::optional<std::pair<int, int>> at; // line, col
    [[nodiscard]] std::string str() const {
        return at ? code + " @ " + std::to_string(at->first) + ":" + std::to_string(at->second)
                  : code;
    }
};

struct Test {
    fs::path path;
    std::vector<std::string> runs;
    int expect_exit = 0;
    bool has_out = false;
    std::vector<std::string> expect_out;
    std::vector<std::size_t> out_line_numbers; // where the EXPECT-OUT lines are (for --update)
    std::string out_prefix;                    // e.g. "// " (for --update)
    std::optional<fs::path> out_file;
    std::vector<ExpectCode> codes;
    std::optional<std::string> xfail;
};

struct Options {
    std::vector<std::pair<std::string, std::string>> defs;
    unsigned jobs = std::max(1U, std::thread::hardware_concurrency());
    std::string filter;
    bool update = false;
    int timeout_s = 60;
    bool quiet = false;
    bool verbose = false;
};

enum class Verdict : std::uint8_t { Pass, Fail, XFail, XPass, Malformed };

struct Report {
    Verdict verdict = Verdict::Pass;
    std::string details; // indented lines
    std::string suffix;  // after the path on the result line, e.g. the XFAIL reason
};

std::string read_file(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

std::string indent(const std::string& text, std::size_t max_lines = 40) {
    std::istringstream in(text);
    std::string out;
    std::string line;
    for (std::size_t n = 0; std::getline(in, line); ++n) {
        if (n == max_lines) {
            out += "      ...\n";
            break;
        }
        out.append("      ").append(line).append("\n");
    }
    return out;
}

// ---------------------------------------------------------------------------------------- parsing

const std::set<std::string> kKeys = {"RUN",         "EXPECT-EXIT", "EXPECT-OUT", "EXPECT-OUT-FILE",
                                     "EXPECT-CODE", "XFAIL"};

// Applies one directive to `t`; returns an error message if the directive is malformed.
std::optional<std::string> apply_directive(Test& t, const std::string& key,
                                           const std::string& value, const std::string& prefix,
                                           std::size_t line) {
    static const std::regex code_re(R"(^([LPNTOVCDFW][0-9]{4})(?:\s*@\s*([0-9]+):([0-9]+))?\s*$)");
    static const std::regex ticket_re(R"(KEEL-[0-9]+)");
    if (key == "RUN") {
        t.runs.push_back(value);
    } else if (key == "EXPECT-EXIT") {
        char* end = nullptr;
        const long v = std::strtol(value.c_str(), &end, 10);
        if (value.empty() || *end != '\0') {
            return "EXPECT-EXIT needs an integer";
        }
        t.expect_exit = static_cast<int>(v);
    } else if (key == "EXPECT-OUT") {
        if (!t.has_out) {
            t.out_prefix = prefix;
        }
        t.has_out = true;
        t.expect_out.push_back(value);
        t.out_line_numbers.push_back(line);
    } else if (key == "EXPECT-OUT-FILE") {
        t.out_file = t.path.parent_path() / value;
    } else if (key == "EXPECT-CODE") {
        std::smatch c;
        if (!std::regex_match(value, c, code_re)) {
            return "EXPECT-CODE needs '<code> [@ <line>:<col>]', got '" + value + "'";
        }
        ExpectCode& e = t.codes.emplace_back(ExpectCode{c[1], std::nullopt});
        if (c[2].matched) {
            e.at = {std::stoi(c[2]), std::stoi(c[3])};
        }
    } else if (key == "XFAIL") {
        if (!std::regex_search(value, ticket_re)) {
            return "XFAIL must name a ticket (KEEL-123): '" + value + "'";
        }
        t.xfail = value;
    }
    return std::nullopt;
}

bool looks_like_directive(const std::string& key) {
    return key.starts_with("RUN") || key.starts_with("EXPECT") || key.starts_with("XFAIL");
}

std::variant<Test, std::string> parse(const fs::path& path) {
    static const std::regex directive(R"(^(\s*(?://|#)\s*)([A-Z][A-Z-]*):(.*)$)");
    Test t;
    t.path = path;
    std::istringstream in(read_file(path));
    std::string line;
    for (std::size_t n = 1; std::getline(in, line); ++n) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        std::smatch m;
        if (!std::regex_match(line, m, directive)) {
            continue;
        }
        const std::string key = m[2];
        std::string value = m[3];
        if (value.starts_with(' ')) {
            value.erase(0, 1);
        }
        const std::string where = path.string() + ":" + std::to_string(n) + ": ";
        if (!kKeys.contains(key)) {
            if (looks_like_directive(key)) {
                return where +
                       std::string("unknown directive '").append(key).append("' (see ktest(1))");
            }
            continue; // an ordinary comment such as "// NOTE: ..."
        }
        if (auto error = apply_directive(t, key, value, m[1], n)) {
            return where + *error;
        }
    }
    if (t.runs.empty()) {
        return path.string() + ": no RUN directive (every test file must have one)";
    }
    if (t.has_out && t.out_file) {
        return path.string() + ": use either EXPECT-OUT or EXPECT-OUT-FILE, not both";
    }
    return t;
}

// --------------------------------------------------------------------------------- substitutions

using Substituted = std::variant<std::string, std::string>; // index 0: command, index 1: error

Substituted error(std::string message) {
    return Substituted(std::in_place_index<1>, std::move(message));
}

Substituted substitute(const std::string& cmd, const Test& t, const fs::path& work,
                       const Options& opt) {
    const fs::path file = fs::absolute(t.path).lexically_normal();
    std::string out;
    for (std::size_t i = 0; i < cmd.size(); ++i) {
        if (cmd[i] != '%') {
            out += cmd[i];
            continue;
        }
        const char next = i + 1 < cmd.size() ? cmd[i + 1] : '\0';
        ++i;
        if (next == 's') {
            out += file.string();
        } else if (next == 'S') {
            out += file.parent_path().string();
        } else if (next == 't') {
            out += work.string();
        } else if (next == '%') {
            out += '%';
        } else if (next == '{') {
            const auto close = cmd.find('}', i);
            const std::string name =
                close == std::string::npos ? "" : cmd.substr(i + 1, close - i - 1);
            const auto def = std::find_if(opt.defs.begin(), opt.defs.end(),
                                          [&](const auto& d) { return d.first == name; });
            if (close == std::string::npos || def == opt.defs.end()) {
                return error("undefined substitution %{" + name + "} (define it with -D)");
            }
            out += def->second;
            i = close;
        } else {
            return error(std::string("unknown substitution '%") + next +
                         "' (write %% for a literal %)");
        }
    }
    return Substituted(std::in_place_index<0>, out);
}

// -------------------------------------------------------------------------------------- processes

struct Outcome {
    enum class Kind : std::uint8_t { Exited, Signaled, TimedOut } kind = Kind::Exited;
    int code = 0;
    std::string out;
    std::string err;
    [[nodiscard]] bool ok() const { return kind == Kind::Exited && code == 0; }
    [[nodiscard]] std::string describe() const {
        switch (kind) {
        case Kind::Exited:
            return "exited " + std::to_string(code);
        case Kind::Signaled:
            return "was killed by signal " + std::to_string(code);
        case Kind::TimedOut:
            return "timed out";
        }
        return "?";
    }
};

// Runs `sh -c cmd` in `cwd`, capturing stdout/stderr through files in `scratch`. Only
// async-signal-safe calls happen between fork and exec, so this is safe with worker threads.
Outcome run_shell(const std::string& cmd, const fs::path& cwd, const fs::path& scratch,
                  int timeout_s) {
    const std::string out_path = (scratch / "stdout").string();
    const std::string err_path = (scratch / "stderr").string();
    const std::string dir = cwd.string();
    const pid_t pid = fork();
    if (pid == 0) {
        setpgid(0, 0); // own process group, so a timeout kills the whole pipeline
        // NOLINTBEGIN(cppcoreguidelines-pro-type-vararg): POSIX open() and execl() are variadic
        const int out_fd = open(out_path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
        const int err_fd = open(err_path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (out_fd < 0 || err_fd < 0 || chdir(dir.c_str()) != 0 || dup2(out_fd, 1) < 0 ||
            dup2(err_fd, 2) < 0) {
            _exit(126);
        }
        execl("/bin/sh", "sh", "-c", cmd.c_str(), static_cast<char*>(nullptr));
        // NOLINTEND(cppcoreguidelines-pro-type-vararg)
        _exit(127);
    }
    Outcome o;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(timeout_s);
    int status = 0;
    while (waitpid(pid, &status, WNOHANG) == 0) {
        if (std::chrono::steady_clock::now() > deadline) {
            kill(-pid, SIGKILL);
            waitpid(pid, &status, 0);
            o.kind = Outcome::Kind::TimedOut;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    if (o.kind != Outcome::Kind::TimedOut) {
        o.kind = WIFSIGNALED(status) ? Outcome::Kind::Signaled : Outcome::Kind::Exited;
        o.code = WIFSIGNALED(status) ? WTERMSIG(status) : WEXITSTATUS(status);
    }
    o.out = read_file(out_path);
    o.err = read_file(err_path);
    return o;
}

// A fresh base/work (%t, the working directory) and base/scratch (captured output), removed on
// scope exit.
struct Workspace {
    fs::path base, work, scratch;
    bool ok = false;
    Workspace() {
        std::string tmpl = (fs::temp_directory_path() / "ktest-XXXXXX").string();
        if (mkdtemp(tmpl.data()) == nullptr) {
            return;
        }
        base = tmpl;
        work = base / "work";
        scratch = base / "scratch";
        ok = fs::create_directory(work) && fs::create_directory(scratch);
    }
    Workspace(const Workspace&) = delete;
    Workspace& operator=(const Workspace&) = delete;
    Workspace(Workspace&&) = delete;
    Workspace& operator=(Workspace&&) = delete;
    ~Workspace() {
        std::error_code ignored;
        fs::remove_all(base, ignored);
    }
};

std::string diff(const std::string& expected, const std::string& actual, const fs::path& scratch) {
    std::ofstream(scratch / "expected", std::ios::binary) << expected;
    std::ofstream(scratch / "actual", std::ios::binary) << actual;
    const fs::path dir = scratch / "diff";
    fs::create_directory(dir);
    return run_shell("diff -u -L expected -L actual ../expected ../actual", dir, dir, 30).out;
}

// ------------------------------------------------------------------------------------ evaluation

std::vector<std::string> check_codes(const Test& t, const std::string& out) {
    struct Actual {
        std::string code;
        int line = 0;
        int col = 0;
        bool used = false;
    };
    std::vector<Actual> actual;
    std::istringstream in(out);
    std::string line;
    for (int n = 1; std::getline(in, line); ++n) {
        const auto j = nlohmann::json::parse(line, nullptr, false);
        if (j.is_discarded() || !j.is_object()) {
            return {"stdout line " + std::to_string(n) +
                    " is not JSON (EXPECT-CODE needs --diag=json output)"};
        }
        if (j.contains("code")) {
            actual.push_back({j["code"].get<std::string>(), j.value("line", 0), j.value("col", 0)});
        }
    }
    std::vector<ExpectCode> wanted =
        t.codes; // positioned expectations claim their diagnostic first
    std::stable_partition(wanted.begin(), wanted.end(),
                          [](const ExpectCode& e) { return e.at.has_value(); });
    std::vector<std::string> problems;
    for (const ExpectCode& e : wanted) {
        auto it = std::find_if(actual.begin(), actual.end(), [&](const Actual& a) {
            return !a.used && a.code == e.code &&
                   (!e.at || (a.line == e.at->first && a.col == e.at->second));
        });
        if (it == actual.end()) {
            problems.push_back("missing diagnostic " + e.str());
        } else {
            it->used = true;
        }
    }
    for (const Actual& a : actual) {
        if (!a.used) {
            problems.push_back("unexpected diagnostic " + a.code + " @ " + std::to_string(a.line) +
                               ":" + std::to_string(a.col));
        }
    }
    return problems;
}

void update_inline(const Test& t, const std::string& out) {
    std::vector<std::string> fresh;
    std::istringstream outs(out);
    for (std::string l; std::getline(outs, l);) {
        fresh.push_back(t.out_prefix + "EXPECT-OUT:" + (l.empty() ? "" : " " + l));
    }
    std::istringstream in(read_file(t.path));
    std::string result;
    std::size_t n = 0;
    for (std::string l; std::getline(in, l);) {
        ++n;
        if (n == t.out_line_numbers.front()) {
            for (const auto& f : fresh) {
                result.append(f).append("\n");
            }
        }
        if (std::find(t.out_line_numbers.begin(), t.out_line_numbers.end(), n) ==
            t.out_line_numbers.end()) {
            result.append(l).append("\n");
        }
    }
    std::ofstream(t.path, std::ios::binary) << result;
}

// Compares (or with --update, rewrites) the expected stdout.
std::optional<std::string> check_stdout(const Test& t, const Options& opt, const std::string& out,
                                        const fs::path& scratch) {
    std::string expected;
    for (const auto& l : t.expect_out) {
        expected.append(l).append("\n");
    }
    if (t.out_file) {
        expected = read_file(*t.out_file);
    }
    if (out == expected) {
        return std::nullopt;
    }
    if (!opt.update) {
        const std::string where = t.out_file ? " from " + t.out_file->filename().string() : "";
        return "stdout differs" + where + ":\n" + diff(expected, out, scratch);
    }
    if (t.out_file) {
        std::ofstream(*t.out_file, std::ios::binary) << out;
    } else if (out.empty() || out.back() != '\n') {
        return "cannot --update: inline EXPECT-OUT needs output ending in a newline; use "
               "EXPECT-OUT-FILE";
    } else {
        update_inline(t, out);
    }
    return std::nullopt;
}

// Checks of the final RUN: how it ended, its stdout, and its diagnostics.
std::vector<std::string> check_final(const Test& t, const Options& opt, const Outcome& last,
                                     const std::string& command, const fs::path& scratch) {
    std::vector<std::string> problems;
    if (last.kind == Outcome::Kind::TimedOut) {
        problems.push_back("timed out after " + std::to_string(opt.timeout_s) + "s: " + command);
    } else if (last.kind == Outcome::Kind::Signaled) {
        problems.push_back("killed by signal " + std::to_string(last.code) + ": " + command);
    } else if (last.code != t.expect_exit) {
        problems.push_back("exit " + std::to_string(last.code) + ", expected " +
                           std::to_string(t.expect_exit) + ": " + command);
        if (last.code == 127) { // the shell's "command not found"
            problems.emplace_back(
                "hint: command not found. Commands run in %t, so -D paths must be absolute");
        }
    }
    if (t.has_out || t.out_file) {
        if (auto p = check_stdout(t, opt, last.out, scratch)) {
            problems.push_back(*p);
        }
    }
    if (!t.codes.empty()) {
        auto code_problems = check_codes(t, last.out);
        problems.insert(problems.end(), code_problems.begin(), code_problems.end());
    }
    return problems;
}

Report verdict(const Test& t, const std::vector<std::string>& problems, const std::string& err,
               const std::string& notes) {
    const bool failed = !problems.empty();
    if (t.xfail) {
        Report r{failed ? Verdict::XFail : Verdict::XPass, "", " (" + *t.xfail + ")"};
        if (!failed) {
            r.details = indent("passed, but is marked XFAIL: " + *t.xfail + " (remove the XFAIL)");
        }
        return r;
    }
    Report r{failed ? Verdict::Fail : Verdict::Pass, "", ""};
    for (const auto& p : problems) {
        r.details += indent(p, 200);
    }
    if (failed && !err.empty()) {
        r.details += indent("stderr:\n" + err);
    }
    r.details += indent(notes);
    return r;
}

Report evaluate(const Test& t, const Options& opt) {
    const Workspace ws;
    if (!ws.ok) {
        return {Verdict::Fail, indent("cannot create a temporary directory"), ""};
    }
    std::vector<std::string> problems;
    std::string notes;
    Outcome last;
    for (std::size_t i = 0; i < t.runs.size() && problems.empty(); ++i) {
        const Substituted cmd = substitute(t.runs[i], t, ws.work, opt);
        if (cmd.index() == 1) {
            return {Verdict::Malformed, indent(t.path.string() + ": " + std::get<1>(cmd)), ""};
        }
        const std::string& command = std::get<0>(cmd);
        last = run_shell(command, ws.work, ws.scratch, opt.timeout_s);
        if (opt.verbose) {
            notes.append("$ ").append(command).append("\n").append(last.out);
        }
        if (i + 1 == t.runs.size()) {
            problems = check_final(t, opt, last, command, ws.scratch);
        } else if (!last.ok()) {
            problems.push_back("RUN " + std::to_string(i + 1) + " of " +
                               std::to_string(t.runs.size()) + " " + last.describe() + ": " +
                               command);
        }
    }
    return verdict(t, problems, last.err, notes);
}

// ------------------------------------------------------------------------------------------ main

int usage(const std::string& message) {
    std::cerr
        << "ktest: " << message
        << "\nusage: ktest [-D name=value] [-j n] [--filter text] [--update] [--timeout s] [-q|-v] "
           "<file-or-directory>...\nsee manual/ktest.1.md\n";
    return 2;
}

// Applies an option that takes a value; returns an exit code on error.
std::optional<int> apply_valued_option(const std::string& a, const std::string& v, Options& opt) {
    if (a == "-D") {
        const auto eq = v.find('=');
        if (eq == std::string::npos) {
            return usage("-D needs name=value");
        }
        if (eq + 1 ==
            v.size()) { // almost always a build bug, e.g. an unset CMake variable (BUG-0010)
            return usage("-D " + v + " has an empty value");
        }
        opt.defs.emplace_back(v.substr(0, eq), v.substr(eq + 1));
        return std::nullopt;
    }
    if (a == "--filter") {
        opt.filter = v;
        return std::nullopt;
    }
    const int n = std::atoi(v.c_str());
    if (n <= 0) {
        return usage(a + " needs a positive number");
    }
    if (a == "-j") {
        opt.jobs = static_cast<unsigned>(n);
    } else {
        opt.timeout_s = n;
    }
    return std::nullopt;
}

// Parses the command line into `opt` and `roots`; returns an exit code on error.
std::optional<int> parse_args(const std::vector<std::string>& args, Options& opt,
                              std::vector<fs::path>& roots) {
    for (std::size_t i = 0; i < args.size(); ++i) {
        const std::string& a = args[i];
        if (a == "-D" || a == "-j" || a == "--timeout" || a == "--filter") {
            if (i + 1 == args.size()) {
                return usage(a + " needs a value");
            }
            if (auto code = apply_valued_option(a, args[++i], opt)) {
                return code;
            }
        } else if (a == "--update") {
            opt.update = true;
        } else if (a == "-q" || a == "--quiet") {
            opt.quiet = true;
        } else if (a == "-v" || a == "--verbose") {
            opt.verbose = true;
        } else if (a.starts_with('-')) {
            return usage("unknown option " + a);
        } else if (!fs::exists(a)) {
            return usage("no such file or directory: " + a);
        } else {
            roots.emplace_back(a);
        }
    }
    if (roots.empty()) {
        return usage("no tests given");
    }
    return std::nullopt;
}

void collect(const fs::path& root, std::vector<fs::path>& out) {
    if (!fs::is_directory(root)) {
        out.push_back(root);
        return;
    }
    for (auto it = fs::recursive_directory_iterator(root); it != fs::recursive_directory_iterator();
         ++it) {
        const auto name = it->path().filename().string();
        const auto ext = it->path().extension();
        if (it->is_directory() && (name == "fixtures" || name == "Inputs")) {
            it.disable_recursion_pending();
        } else if (it->is_regular_file() && (ext == ".kl" || ext == ".ktest")) {
            out.push_back(it->path());
        }
    }
}

std::vector<Report> run_all(const std::vector<fs::path>& files, const Options& opt) {
    std::vector<Report> reports(files.size());
    std::atomic<std::size_t> next{0};
    std::vector<std::thread> workers;
    for (unsigned w = 0; w < std::min<std::size_t>(opt.jobs, files.size()); ++w) {
        workers.emplace_back([&] {
            for (std::size_t i = next++; i < files.size(); i = next++) {
                auto parsed = parse(files[i]);
                reports[i] = parsed.index() == 1
                                 ? Report{Verdict::Malformed, indent(std::get<1>(parsed)), ""}
                                 : evaluate(std::get<0>(parsed), opt);
            }
        });
    }
    for (auto& w : workers) {
        w.join();
    }
    return reports;
}

std::string tag_of(Verdict v) {
    switch (v) {
    case Verdict::Pass:
        return "PASS ";
    case Verdict::Fail:
        return "FAIL ";
    case Verdict::XPass:
        return "XPASS";
    case Verdict::XFail:
        return "XFAIL";
    case Verdict::Malformed:
        return "ERROR";
    }
    return "?????";
}

int print_reports(const std::vector<fs::path>& files, const std::vector<Report>& reports,
                  const Options& opt) {
    auto count = [&](Verdict v) {
        return std::count_if(reports.begin(), reports.end(),
                             [v](const Report& r) { return r.verdict == v; });
    };
    const auto passed = count(Verdict::Pass);
    const auto failed = count(Verdict::Fail) + count(Verdict::XPass);
    const auto xfailed = count(Verdict::XFail);
    const auto malformed = count(Verdict::Malformed);
    for (std::size_t i = 0; i < files.size(); ++i) {
        const Report& r = reports[i];
        const bool interesting = r.verdict != Verdict::Pass && r.verdict != Verdict::XFail;
        if (!opt.quiet || interesting) {
            std::cout << tag_of(r.verdict) << " " << files[i].string() << r.suffix << "\n"
                      << r.details;
        }
    }
    std::cout << "\nktest: " << passed << " passed, " << failed << " failed";
    if (xfailed != 0) {
        std::cout << ", " << xfailed << " expected failure" << (xfailed == 1 ? "" : "s");
    }
    if (malformed != 0) {
        std::cout << ", " << malformed << " malformed test" << (malformed == 1 ? "" : "s");
    }
    std::cout << '\n' << std::flush;
    if (malformed != 0) {
        return 2;
    }
    return failed != 0 ? 1 : 0;
}

} // namespace

int main(int argc, char** argv) {
    Options opt;
    std::vector<fs::path> roots;
    if (auto code = parse_args(std::vector<std::string>(argv + 1, argv + argc), opt, roots)) {
        return *code;
    }
    std::vector<fs::path> files;
    for (const auto& r : roots) {
        collect(r, files);
    }
    std::sort(files.begin(), files.end());
    files.erase(std::unique(files.begin(), files.end()), files.end());
    std::erase_if(
        files, [&](const fs::path& p) { return p.string().find(opt.filter) == std::string::npos; });
    return print_reports(files, run_all(files, opt), opt);
}
