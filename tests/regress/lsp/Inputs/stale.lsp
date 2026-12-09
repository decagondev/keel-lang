# keel-lsp(1) Proving: an edit while a slow proof runs (8 lemmas, each the solver gives up on
# after 300 ms) cancels it, and nothing of it is published: the status of the newer text, blocked
# by an error, is the only one.
init
open pkg/src/main.kl
sleep 0.8
replace pkg/src/main.kl "fn main() {}" "fn main() { let x: bool = 1 }"
sleep 1.5
proved pkg/src/main.kl
proof pkg/src/main.kl
shutdown
