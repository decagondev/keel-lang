# keel-lsp(1) Positions: characters after a 4-byte and a 2-byte one, and a ranged change.
open text.kl
hover text.kl "x)"
definition text.kl "x)"
rename text.kl "x)" count
edit text.kl "x)" 1 "x +% 1"
diags
rename text.kl "x +%" n
hover text.kl "y\n"
shutdown
