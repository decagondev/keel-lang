# keel-lsp(1) Diagnostics: front end on each change (a warning, then an error with a label),
# then a proof failure with its counterexample; fixed, the file's list is emptied.
init
open diag.kl
proof diag.kl
diags
replace diag.kl "let h = half(4)" "let h: bool = half(4)"
diags
proof diag.kl
replace diag.kl "let h: bool = half(4)" "let h = half(4)\n    let k = h +"
diags
set diag.kl "fn main() {}\n"
proof diag.kl
diags
shutdown
