// Helpers shared by the solver tests: run an SMT-LIB script through Z3's own parser, and check a
// model against a query with the logic evaluator.
#pragma once

#include "keel/logic.h"

#include <z3.h>

#include <optional>
#include <string>

namespace smt_check {

// "sat", "unsat" or "unknown", from Z3 reading `script` (keel's printer output) itself, within
// `timeout_ms` (a script has no limit of its own).
inline std::string run_script(const std::string& script, unsigned timeout_ms = 2000) {
    Z3_config cfg = Z3_mk_config();
    Z3_context ctx = Z3_mk_context(cfg);
    Z3_del_config(cfg);
    Z3_set_error_handler(ctx, nullptr);
    const std::string limited =
        "(set-option :timeout " + std::to_string(timeout_ms) + ")\n" + script;
    const char* raw = Z3_eval_smtlib2_string(ctx, limited.c_str());
    std::string out = raw == nullptr ? "" : raw;
    const Z3_error_code err = Z3_get_error_code(ctx);
    if (err != Z3_OK) {
        out = std::string("error: ") + Z3_get_error_msg(ctx, err);
    }
    Z3_del_context(ctx);
    while (!out.empty() && (out.back() == '\n' || out.back() == ' ')) {
        out.pop_back();
    }
    return out;
}

// Does the model make every assumption true and the goal false? Nothing when it cannot be told
// (a quantifier, a function, or a division by zero, which the model may define as it likes).
inline std::optional<bool> refutes(keel::logic::Logic& l, const keel::logic::Query& q,
                                   const keel::logic::Assignment& model) {
    const auto v = keel::logic::evaluate(l.all({l.all(q.assumptions), l.negate(q.goal)}), model);
    if (!v) {
        return std::nullopt;
    }
    return v->truth;
}

} // namespace smt_check
