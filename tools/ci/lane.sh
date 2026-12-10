#!/usr/bin/env bash
# CI lanes. The workflow (.github/workflows/ci.yml) only provisions runners and calls this script,
# so every lane runs identically on a laptop (ADR-0013).
#
#   tools/ci/lane.sh deps   <preset>   install CI dependencies (runners only; uses sudo/brew/pip)
#   tools/ci/lane.sh build  <preset>   configure + build with a CMake preset
#   tools/ci/lane.sh test   <preset>   run every ctest label for that build
#   tools/ci/lane.sh boot   <preset>   boot examples/kernel/hello in QEMU and show its serial output
#   tools/ci/lane.sh format            clang-format check of all C++ sources
#   tools/ci/lane.sh site              build the docs site, std's API pages included (needs keel)
#   tools/ci/lane.sh living            DEVLOG entry present for code/doc changes (LIVING-001)
#   tools/ci/lane.sh fuzz <target> [s] build the fuzz preset and fuzz one target (default 600 s)
#   tools/ci/lane.sh gate              fail unless every job in $NEEDS (toJSON(needs)) succeeded
#   tools/ci/lane.sh cross             nightly: std, examples, corpus under 6 seeds and cvc5 (KEEL-043)
#   tools/ci/lane.sh bench             Keel against C: CPU time and instructions within 5% (KEEL-061)
#
# Environment: Z3_ROOT (auto-detected from the pip z3 package), KEEL_STRICT_Z3 (CI sets ON),
#              CVC5_ROOT (default: the pinned release `deps` downloads, when it is there),
#              BENCH_MAX_RATIO (bench's limit, default 1.05; nightly CI 1.15), BENCH_CPU (pin to it),
#              CXX (compiler override), CLANG_FORMAT (formatter binary), KEEL (the keel the site
#              lane runs; default build/release/bin/keel).
set -euo pipefail

readonly Z3_PIP_VERSION="4.13.4.0"   # keep in step with KEEL_Z3_PINNED in CMakeLists.txt (ADR-0012)
# cvc5, the second solver (KEEL-043): the static Linux release, by its SHA-256. In step with
# KEEL_CVC5_PINNED in CMakeLists.txt.
readonly CVC5_VERSION="1.3.1"
readonly CVC5_URL="https://github.com/cvc5/cvc5/releases/download/cvc5-${CVC5_VERSION}/cvc5-Linux-x86_64-static.zip"
readonly CVC5_SHA256="1a1cda20d2df4938fa4944a69f33ddc9172e319ece0eed0aa09c4d7abede3ed1"
readonly CVC5_HOME="${HOME}/.cache/keel/cvc5-${CVC5_VERSION}"
cd "$(dirname "$0")/../.."

log() { printf '\n== %s\n' "$*"; }
die() { printf 'lane.sh: %s\n' "$*" >&2; exit 2; }
need_preset() { [[ -n "${1:-}" ]] || die "lane '$lane' needs a preset (dev, release, asan-ubsan, coverage)"; }

detect_z3_root() {
    if [[ -z "${Z3_ROOT:-}" ]] && python3 -c 'import z3' 2>/dev/null; then
        Z3_ROOT="$(python3 -c 'import os, z3; print(os.path.dirname(z3.__file__))')"
        export Z3_ROOT
    fi
}

detect_cvc5_root() {
    if [[ -z "${CVC5_ROOT:-}" && -d "${CVC5_HOME}/cvc5-Linux-x86_64-static" ]]; then
        export CVC5_ROOT="${CVC5_HOME}/cvc5-Linux-x86_64-static"
    fi
}

# The pinned cvc5, checked against its SHA-256, into $CVC5_HOME (Linux x86-64 only).
fetch_cvc5() {
    [[ "$(uname -sm)" == "Linux x86_64" ]] || return 0
    [[ -d "${CVC5_HOME}/cvc5-Linux-x86_64-static" ]] && return 0
    mkdir -p "${CVC5_HOME}"
    local zip="${CVC5_HOME}/cvc5.zip"
    curl -fsSL --retry 3 -o "$zip" "$CVC5_URL"
    echo "${CVC5_SHA256}  ${zip}" | sha256sum -c --quiet - || die "cvc5 ${CVC5_VERSION}: wrong SHA-256"
    (cd "${CVC5_HOME}" && unzip -q cvc5.zip && rm cvc5.zip)
}

lane_deps() {
    need_preset "$1"
    if [[ "$(uname)" == "Darwin" ]]; then
        brew install --quiet z3 ccache cbmc     # newest Z3: the upgrade canary (ADR-0013)
        python3 -m pip install --quiet ninja markdown pyyaml jsonschema
    else
        python3 -m pip install --quiet "z3-solver==${Z3_PIP_VERSION}" ninja markdown pyyaml jsonschema
        local pkgs=(ccache cbmc qemu-system-misc qemu-system-x86 valgrind) # RT-001; boot; bench
        if [[ "$1" == "asan-ubsan" || "$1" == "fuzz" ]]; then   # sanitizer runtime + libFuzzer
            pkgs+=("libclang-rt-$(clang++ -dumpversion | cut -d. -f1)-dev")
        fi
        sudo apt-get update -qq
        sudo apt-get install -y -qq "${pkgs[@]}"
        if [[ "$1" != "fuzz" ]]; then fetch_cvc5; fi    # optional: a build without it works too
    fi
}

lane_build() {
    need_preset "$1"
    detect_z3_root
    detect_cvc5_root
    local args=("-DKEEL_STRICT_Z3=${KEEL_STRICT_Z3:-OFF}")   # never empty: bash 3.2 + set -u
    if [[ -n "${Z3_ROOT:-}" ]]; then args+=("-DZ3_ROOT=${Z3_ROOT}"); fi
    if [[ -n "${CVC5_ROOT:-}" ]]; then args+=("-DCVC5_ROOT=${CVC5_ROOT}"); fi
    if command -v ccache >/dev/null; then args+=("-DCMAKE_CXX_COMPILER_LAUNCHER=ccache"); fi
    log "configure ($1)"; cmake --preset "$1" "${args[@]}"
    log "build ($1)";     cmake --build --preset "$1"
}

# Every label but `run`, which is the codegen lane's.
lane_test() {
    need_preset "$1"
    log "test ($1): every label but run (lane codegen)"
    ctest --preset "$1" -LE '^run$'
}

# The generated-C lane (KEEL-058, CG-001, CG-002): every program of tests/run/ through
# tests/run/run_matrix.sh: gcc and clang at -O0, -O1 and -O2, and under ASan and UBSan, all
# printing the same. KEEL_CI=1 makes a missing gcc or clang a failure instead of a skip.
lane_codegen() {
    need_preset "$1"
    log "codegen ($1): label run, with $(gcc --version | head -1) and $(clang --version | head -1)"
    KEEL_CI=1 ctest --preset "$1" -L '^run$' --output-on-failure
}

# KEEL-086's acceptance: examples/kernel/hello, built by this preset's keel, boots in QEMU and
# prints `hello from keel` on its serial port, which the log shows; then QEMU's isa-debug-exit
# status is 33 (35 is a panic; a kernel that never ends is stopped after a minute, status 124).
lane_boot() {
    need_preset "$1"
    local keel="$PWD/build/$1/bin/keel"
    [[ -x "$keel" ]] || die "lane boot needs a build: tools/ci/lane.sh build $1"
    command -v qemu-system-x86_64 >/dev/null || die "lane boot needs qemu-system-x86_64 (lane deps)"
    log "boot ($1): examples/kernel/hello in $(qemu-system-x86_64 --version | head -1)"
    local dir status=0
    dir="$(mktemp -d)"
    cp -R examples/kernel/hello/. "$dir"
    (cd "$dir" && "$keel" build -q)
    timeout 60 qemu-system-x86_64 -kernel "$dir/.keel/build/hello-kernel.elf" -display none \
        -serial "file:$dir/serial.txt" -device isa-debug-exit,iobase=0xf4,iosize=0x04 || status=$?
    printf -- '-- serial:\n%s\n-- qemu status: %s\n' "$(cat "$dir/serial.txt")" "$status"
    [[ "$(cat "$dir/serial.txt")" == "hello from keel" && "$status" == 33 ]] ||
        die "boot: expected 'hello from keel' on serial and status 33"
}

lane_format() {
    local fmt="${CLANG_FORMAT:-$(command -v clang-format-18 || command -v clang-format || true)}"
    [[ -n "$fmt" ]] || die "clang-format not found"
    log "format ($("$fmt" --version))"
    local files
    if git rev-parse --is-inside-work-tree >/dev/null 2>&1; then
        files=$(git ls-files -- '*.cpp' '*.h')
    else
        files=$(find compiler tests tools -name '*.cpp' -o -name '*.h')
    fi
    # shellcheck disable=SC2086  # word-splitting the file list is intended
    "$fmt" --dry-run --Werror $files
    echo "format OK ($(wc -w <<<"$files") files)"
}

# Needs a release keel (KEEL-101). Two workflows run this lane: full.yml's site job and pages.yml,
# which publishes; a change to what it needs must reach both (BUG-0056).
lane_site() {
    local keel="${KEEL:-build/release/bin/keel}"
    [[ -x "$keel" ]] || die "site needs $keel for std's API pages (tools/ci/lane.sh build release)"
    log "site"
    python3 tools/site/build.py
    "$keel" doc --std -o site/api/std   # KEEL-101: std's API pages, linked as the API tab
    python3 tools/site/check_links.py site   # SITE-001: broken internal links fail CI
    python3 tools/manual/extract_examples.py --manual manual --check   # manual example tags well formed
}

# Fuzz one target (Testing Strategy §8). New inputs go to build/fuzz/corpus/<target>; crashes to
# build/fuzz/artifacts/ (the nightly job uploads them). Triage: living/BUGS_AND_MITIGATIONS.md.
lane_fuzz() {
    local target="${1:-}" seconds="${2:-600}"
    if [[ "$seconds" =~ ^([0-9]+)m$ ]]; then seconds=$(( BASH_REMATCH[1] * 60 )); fi # `330m`
    if [[ -z "$target" || ! -d "tests/fuzz/$target" ]]; then
        local known=() d
        for d in tests/fuzz/*/; do known+=("$(basename "$d")"); done
        die "fuzz needs a target: ${known[*]}"
    fi
    lane_build fuzz
    mkdir -p "build/fuzz/corpus/$target" build/fuzz/artifacts
        local dict=() # keel.dict (tools/fuzz/seed_corpus.py): every keyword and operator, for lex and parse
    [[ -f "tests/fuzz/$target/keel.dict" ]] && dict=(-dict="tests/fuzz/$target/keel.dict")
    log "fuzz $target for ${seconds}s"
    "build/fuzz/tests/fuzz/fuzz_$target" -max_total_time="$seconds" -max_len=4096 -print_final_stats=1 \
        "${dict[@]}" -artifact_prefix="build/fuzz/artifacts/$target-" \
        "build/fuzz/corpus/$target" "tests/fuzz/$target/corpus"
}

# After a failed fuzz run: one issue per input left in build/fuzz/artifacts (KEEL-019, FUZZ-002).
lane_report_crash() {
    local target="${1:-}" run_url="${2:-}"
    [[ -n "$target" && -n "$run_url" ]] || die "report_crash needs <target> <run-url>"
    log "report_crash $target"
    python3 tools/ci/file_fuzz_crash.py --target "$target" --artifacts build/fuzz/artifacts --run-url "$run_url"
}

# Mutation testing of the proof corpus (KEEL-044, VC-002): every mutant of a verified program must
# fail to prove, or be triaged in tests/proofs/mutation/triage.txt; at least 95% of the scored ones
# must be killed. Needs a release build (lane build release). The report is build/mutation.json.
lane_proofs() {
    local keel=build/release/bin/keel
    [[ -x "$keel" ]] || die "proofs needs $keel (tools/ci/lane.sh build release)"
    log "proofs (mutation testing)"
    python3 tools/mutate/keel_mutate.py --keel "$keel" --triage tests/proofs/mutation/triage.txt \
        --min-score 95 --jobs "$(nproc)" --report build/mutation.json \
        tests/proofs/must_pass/*.kl examples/add.kl examples/basics.kl examples/sum.kl examples/max_of.kl
}

# Compares with the PR's base branch (GitHub), else KEEL_LIVING_BASE, else origin/main, else HEAD~1.
# Nightly (KEEL-043): every proof of std, the examples and the corpus under seeds 0 to 5 and checked
# by cvc5. Fails on any W0100 (a flaky proof) and on any disagreement between the solvers.
lane_cross() {
    local keel="${KEEL:-build/release/bin/keel}"
    [[ -x "$keel" ]] || die "cross needs $keel (tools/ci/lane.sh build release)"
    "$keel" --version | grep -q cvc5 || die "cross needs a keel built with cvc5 (lane.sh deps fetches it)"
    log "cross (--stability 5 --cross cvc5)"
    python3 tools/ci/cross_check.py --keel "$keel" --seeds 5 --cross cvc5
}

# Keel against C (KEEL-061, bench/README.md): each benchmark's CPU time, the fastest of 15 runs,
# and its instructions executed (exact, by cachegrind), against the same algorithm in C. Fails
# above BENCH_MAX_RATIO: 1.05, the gate, on a quiet machine; nightly CI reports with 1.15, since
# shared runners are noisy. Writes build/bench-time.json and build/bench-instructions.json.
lane_bench() {
    local keel="${KEEL:-build/release/bin/keel}" max="${BENCH_MAX_RATIO:-1.05}" status=0
    [[ -x "$keel" ]] || die "bench needs $keel (tools/ci/lane.sh build release)"
    local pin=()
    if [[ -n "${BENCH_CPU:-}" ]]; then pin=(--cpu "$BENCH_CPU"); fi
    mkdir -p build
    log "bench: CPU time (limit ${max})"
    python3 bench/run.py --keel "$keel" --runs 15 --max-ratio "$max" "${pin[@]}" \
        --json build/bench-time.json || status=1
    if command -v valgrind >/dev/null; then
        log "bench: instructions (limit ${max})"
        python3 bench/run.py --keel "$keel" --measure instructions --max-ratio "$max" \
            --json build/bench-instructions.json || status=1
    else
        echo "lane.sh: no valgrind: instructions not measured"
    fi
    # The self-hosted front end against the C++ one (KEEL-111, KEEL-112, KEEL-113, KEEL-136,
    # KEEL-138): `keelc lex` against the lexer, `keelc parse` against lexer and parser, `keelc
    # resolve` against those and the resolver, `keelc check` against those and the checker, `keelc
    # hir` against `keel check --dump-hir`, `keelc kir` against `keel check --dump-kir` and `keelc
    # own` against owndump (KEEL-137), each at most 2x the time on the same corpus.
    local tools="${SELFHOST_TOOLS:-build/release/tests/tools}" self stage
    [[ -x "$tools/keel_lexdump" && -x "$tools/keel_frontdump" && -x "$tools/keel_namedump" &&
        -x "$tools/keel_typedump" && -x "$tools/keel_owndump" ]] ||
        die "bench needs $tools/keel_lexdump, keel_frontdump, keel_namedump, keel_typedump and keel_owndump (tools/ci/lane.sh build release)"
    self="$(mktemp -d)"
    cp -R keelc/keel.toml keelc/src "$self/"
    if "$keel" -C "$self" build -q; then
        : > build/bench-selfhost.json
        for stage in lex parse resolve check hir kir own; do
            log "bench: keelc $stage against the C++ front end (limit ${SELFHOST_MAX_RATIO:-2})"
            local ref="$tools/keel_lexdump"
            [[ "$stage" == parse ]] && ref="$tools/keel_frontdump"
            [[ "$stage" == resolve ]] && ref="$tools/keel_namedump"
            [[ "$stage" == check ]] && ref="$tools/keel_typedump"
            [[ "$stage" == own ]] && ref="$tools/keel_owndump"
            [[ "$stage" == hir || "$stage" == kir ]] && ref="$keel"
            python3 tools/selfhost/lexdiff.py --ref "$ref" --new "$self/.keel/build/keelc" \
                --stage "$stage" bench --max-ratio "${SELFHOST_MAX_RATIO:-2}" --keel "$keel" |
                tee -a build/bench-selfhost.json || status=1
        done
    else
        status=1
    fi
    return "$status"
}

lane_living() {
    local base="${KEEL_LIVING_BASE:-}"
    if [[ -z "$base" && -n "${GITHUB_BASE_REF:-}" ]]; then base="origin/${GITHUB_BASE_REF}"; fi
    if [[ -z "$base" ]] && git rev-parse -q --verify origin/main >/dev/null; then base="origin/main"; fi
    if [[ -z "$base" ]] && git rev-parse -q --verify HEAD~1 >/dev/null; then base="HEAD~1"; fi
    [[ -n "$base" ]] || { echo "living: no base commit to compare with"; return 0; }
    log "living (base: $base)"
    python3 tools/ci/check_living_docs.py --base "$base"
}

# The merge gate behind the single required check `ci-ok`. Anything but "success" blocks:
# failure, cancelled and skipped all fail the gate (ADR-0013).
lane_gate() {
    [[ -n "${NEEDS:-}" ]] || die "gate needs NEEDS=<toJSON(needs)>"
    log "gate"
    python3 - <<'PY'
import json, os, sys
needs = json.loads(os.environ["NEEDS"])
if not needs:
    sys.exit("gate: no jobs to check (is `needs:` empty?)")
for job, info in sorted(needs.items()):
    print(f"  {job:<12} {info.get('result')}")
bad = [j for j, i in needs.items() if i.get("result") != "success"]
sys.exit(f"gate: blocked by {', '.join(sorted(bad))}" if bad else 0)
PY
}

lane="${1:-}"; shift || true
case "$lane" in
    deps|build|test|codegen|boot) "lane_$lane" "${1:-}" ;;
    fuzz)             lane_fuzz "${1:-}" "${2:-600}" ;;
    report_crash)     lane_report_crash "${1:-}" "${2:-}" ;;
    format|site|living|gate|proofs|cross|bench) "lane_$lane" ;;
    *) die "usage: tools/ci/lane.sh {deps|build|test|codegen|boot} <preset> | fuzz <target> [seconds|<n>m] | report_crash <target> <run-url> | {format|site|living|gate|proofs|cross|bench}" ;;
esac
