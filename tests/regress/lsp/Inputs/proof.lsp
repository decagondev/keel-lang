# keel-lsp(1) Proving: each function's status in keel/proofStatus and its code lens; an edit
# that changes no proof is answered from the cache; errors block proving.
init
open kinds.kl
lens kinds.kl
proof kinds.kl
lens kinds.kl
replace kinds.kl "fn main() {" "/// The entry.\nfn main() {"
proof kinds.kl
lens kinds.kl
replace kinds.kl "= x + 1" "= x + 1 + x"
proof kinds.kl
lens kinds.kl
replace kinds.kl "let y = LIMIT" "let y = LIMIT +"
proof kinds.kl
lens kinds.kl
shutdown
