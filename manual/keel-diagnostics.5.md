---
title: keel-diagnostics(5)
section: manual
man: "5"
summary: Diagnostic output formats, including the machine-readable JSON lines contract (schema 1) and the human format.
---

# keel-diagnostics(5)

## NAME

keel-diagnostics: how keel reports errors, warnings and notes

**Available:** W0 (JSON and human), W6 (SARIF, KEEL-104)

## SYNOPSIS

```sh
keel <command>                     # human format, coloured on a terminal
keel <command> --diag=json         # JSON lines, schema 1
keel <command> --diag=sarif        # one SARIF 2.1.0 log, for code-scanning tools
```

## DESCRIPTION

Every problem keel finds is a **diagnostic**. It has a stable code (see keel-errors(7)), a severity, a message, usually a source location, and optional labels, notes, a help line and a counterexample.

Before output, diagnostics are:

1. **Sorted.** Diagnostics without a location come first, then by file (in the order files were loaded), start offset, end offset, code, and then message and the remaining fields. The output order therefore never depends on the order in which compiler stages, or parallel proof workers, found them.
2. **Deduplicated.** Exact duplicates (every field equal) are printed once.

## JSON LINES (`--diag=json`)

The output is UTF-8 text with **one JSON object per line** and no other output on stdout. There are three kinds of line, always in this order:

```json
{"schema":1,"keel":"0.1.0"}
{"code":"V0003","severity":"error","message":"arithmetic overflow possible","file":"src/main.kl","line":2,"col":5,"end_line":2,"end_col":10,"labels":[{"file":"src/main.kl","line":2,"col":5,"end_line":2,"end_col":10,"text":"u32 addition may exceed u32.MAX"}],"notes":[],"help":"add a precondition, e.g. `requires a + b <= u32.MAX`","counterexample":{"a":"4294967295","b":"1"}}
{"summary":{"errors":1,"warnings":0,"notes":0}}
```

1. **Header:** exactly one, first. `schema` is the integer version of this format, and `keel` is the toolchain version.
2. **Diagnostic:** zero or more.
3. **Summary:** exactly one, last. It holds the counts by severity after deduplication.

### Diagnostic fields

| Field | Type | Presence | Meaning |
|---|---|---|---|
| `code` | string, `[LPNTOVCDFW][0-9]{4}` | always | Stable code. See keel-errors(7) |
| `severity` | `"error"` \| `"warning"` \| `"note"` | always | |
| `message` | string | always | One line, no trailing period |
| `file` | string | with a location | Path as given to keel |
| `line`, `col` | integer ≥ 1 | with a location | Start position |
| `end_line`, `end_col` | integer ≥ 1 | with a location | End position (exclusive). Equal to the start for an empty span |
| `labels` | array of label | always (may be empty) | Secondary locations, each with `file`, `line`, `col`, `end_line`, `end_col`, `text` |
| `notes` | array of string | always (may be empty) | Extra context |
| `help` | string | optional | One concrete next step |
| `counterexample` | object, string to string | optional | Source variable name to value, as Keel literals, in source order |

Positions are 1-based. **Columns count UTF-8 characters, not bytes.** A tab counts as one column.

The location fields (`file` to `end_col`) are either all present or all absent. They are absent for diagnostics that concern the whole invocation, such as D0003 (no keel.toml).

### Encoding guarantees

- Every line is valid JSON and valid UTF-8, even if a message or a source snippet contained invalid UTF-8. Invalid bytes are replaced with U+FFFD.
- Control characters are escaped (`\n`, `\t`, `\u001b`, …). A diagnostic never spans more than one line of output.
- Field order is fixed as shown above. Consumers must not depend on it. Producers keep it for diff-friendly logs.

### Versioning

The schema version changes **only** for breaking changes. New optional fields may appear at any time, so consumers must ignore unknown fields. A machine-checkable description is in [keel-diagnostics.schema.json](keel-diagnostics.schema.json) (JSON Schema 2020-12). keel's own tests validate every line of their output against it.

## SARIF (`--diag=sarif`)

The output is one [SARIF 2.1.0](https://docs.oasis-open.org/sarif/sarif/v2.1.0/sarif-v2.1.0.html) log: a single JSON document followed by a newline, and nothing else on stdout. Code-scanning tools read it, such as GitHub's `upload-sarif` action. It holds the same diagnostics as `--diag=json`, sorted and deduplicated the same way.

### Which commands

`keel check`, `keel prove`, `keel build`, `keel fmt` and `keel doc` take `--diag=sarif`. `keel fmt` writes one log for all the files it formats.

Every other command refuses it (exit 2): `run` and `test`, whose programs print on stdout too, and `new`, `explain`, `audit` and `lsp`, which print reports, not diagnostics. So do the options that print text on stdout: the `--dump-*` options, `keel prove --explain`, `keel fmt --check` and `keel doc --open`.

### The log

```json
{"$schema":"https://docs.oasis-open.org/sarif/sarif/v2.1.0/errata01/os/schemas/sarif-schema-2.1.0.json",
 "version":"2.1.0",
 "runs":[{
  "tool":{"driver":{"name":"keel","version":"0.1.0","semanticVersion":"0.1.0",
   "informationUri":"https://keel-lang.vortixwave.com/",
   "rules":[{"id":"V0003","shortDescription":{"text":"arithmetic overflow possible"},
     "helpUri":"https://keel-lang.vortixwave.com/manual/keel-errors.7.html#v0003-arithmetic-overflow-possible",
     "defaultConfiguration":{"level":"error"}}]}},
  "originalUriBaseIds":{"SRCROOT":{"uri":"file:///home/me/ring/"}},
  "columnKind":"unicodeCodePoints",
  "results":[{"ruleId":"V0003","ruleIndex":0,"level":"error",
   "message":{"text":"arithmetic overflow possible\ncounterexample: a = 4294967295, b = 1\nhelp: add a precondition, e.g. `requires a + b <= u32.MAX`"},
   "locations":[{"physicalLocation":{"artifactLocation":{"uri":"src/main.kl","uriBaseId":"SRCROOT"},
     "region":{"startLine":2,"startColumn":5,"endLine":2,"endColumn":10}}}],
   "relatedLocations":[{"id":1,"physicalLocation":{"artifactLocation":{"uri":"src/main.kl","uriBaseId":"SRCROOT"},
     "region":{"startLine":2,"startColumn":5,"endLine":2,"endColumn":10}},
     "message":{"text":"u32 addition may exceed u32.MAX"}}],
   "properties":{"notes":[],"help":"add a precondition, e.g. `requires a + b <= u32.MAX`",
     "counterexample":{"a":"4294967295","b":"1"}}}]}]}
```

(Laid out over lines here; keel writes it on one line.)

- **One run,** whose tool is keel at its version.
- **Rules:** one per code that has a result, in the order the codes first appear. Each has:
  - its code as `id`;
  - its keel-errors(7) title as `shortDescription`;
  - `helpUri`: its entry in keel-errors(7) on the docs site;
  - its severity as the default level.

  `keel explain CODE` prints the same entry.
- **Results:** one per diagnostic, in output order.
  - `ruleId` is its code, `ruleIndex` that rule's place.
  - `level` is `error`, `warning` or `note`, as its severity.
  - **The message** is its message, then each note (`note: …`), its counterexample and its help, one per line, as the human format orders them.
  - **One location,** the primary span. A diagnostic with no location, such as D0003, has none.
  - **Labels** are `relatedLocations`, numbered from 1, each with its text.
  - **`properties`** keeps the parts for tools: `notes`, `help` when there is one, and `counterexample`, a variable-to-value object in source order.
- **Regions** count lines from 1 and columns in Unicode characters, as `--diag=json` does (`columnKind` says so). `endColumn` is exclusive.

### Paths

A file under the project root is named relative to it, with `uriBaseId` `SRCROOT`; `originalUriBaseIds` gives the root's absolute `file://` URI, ending in `/`. **The project root** is the package's directory (the one holding keel.toml) when the command works on a package, and otherwise the current directory, or `-C`'s.

- A file outside the root is named by its absolute `file://` URI, with no `uriBaseId`.
- A file of the standard library, built into keel, is named `std/…` with `uriBaseId` `KEELSTD`, which has a description and no URI.
- Paths are URI references: `/` between segments, and each byte outside `A-Za-z0-9-._~` written `%XX`.

### Versioning

The log follows the SARIF 2.1.0 schema; keel's tests validate their output against the OASIS schema. Within that, keel may add `properties` and rule fields at any time, as it may add JSON fields.

## HUMAN FORMAT (default)

```text
error[V0003]: arithmetic overflow possible
 --> src/main.kl:2:5
  |
2 |     a + b
  |     ^^^^^ u32 addition may exceed u32.MAX
  = counterexample: a = 4294967295, b = 1
  = help: add a precondition, e.g. `requires a + b <= u32.MAX`

1 error
```

- **Header:** `severity[CODE]: message`.
- **Location:** `-->` line with `file:line:col`, then the source line with the span underlined by `^` (primary) or `-` (secondary label), followed by the label text. Labels in another file get their own `-->` block. A span covering several lines is underlined to the end of its first line, and its text is suffixed with `(continues to line N)`. Snippet lines that are not adjacent are separated by `...`, and the `-->` line always points at the primary location.
- **Trailer lines:** `= note: …`, `= counterexample: …`, `= help: …`, in that order.
- **Summary:** `N errors, M warnings, K notes` is printed at the end when there is anything to report. Zero counts are left out.
- **Safety:** control characters from source text and messages are shown as U+FFFD (`�`), so a source file cannot send escape sequences to your terminal. Invalid UTF-8 is shown the same way.
- **Display:** tabs are shown as four spaces, and underlines line up with them.
- **Colour:** used only when stdout is a terminal and `NO_COLOR` is unset. `--color=always|never` overrides this.

The human format is for people and may change between releases. **Tools must use `--diag=json`,** or `--diag=sarif` for code-scanning tools.

## EXAMPLES

```sh
keel prove --diag=json | jq -r 'select(.code) | "\(.file):\(.line): \(.code) \(.message)"'
keel prove --diag=json | tail -1 | jq .summary.errors
keel check --diag=sarif > keel.sarif     # then upload keel.sarif to code scanning
```

## SEE ALSO

[keel-errors(7)](keel-errors.7.md), [keel-agents(7)](keel-agents.7.md), [keel(1)](keel.1.md)
