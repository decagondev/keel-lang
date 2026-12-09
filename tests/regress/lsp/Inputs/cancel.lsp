# keel-lsp(1) Proving: edits in quick succession; each one cancels the proving of the one
# before, and no status for a version comes after one for a newer version.
init
open kinds.kl
replace kinds.kl "x < 100" "x < 101"
replace kinds.kl "x < 101" "x < 102"
replace kinds.kl "x < 102" "x < 103"
replace kinds.kl "x < 103" "x < 104"
proved kinds.kl
proof kinds.kl
shutdown
