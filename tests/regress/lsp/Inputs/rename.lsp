# keel-lsp(1) Rename: every kind the project declares; refused for built-ins, std, keywords and
# non-names, and when the renamed project would have a new error or a name would refer elsewhere.
init
open kinds.kl
open cap.kl
prepare kinds.kl "State {"
prepare kinds.kl "u32\n}"
prepare kinds.kl "fn main"
rename kinds.kl "Closed(3" Shut
rename kinds.kl "Pair {" Couple
rename kinds.kl "left: 1" lo
rename kinds.kl "width()" span
rename kinds.kl "LIMIT\n    for" MAX
rename kinds.kl "inner" i
rename kinds.kl "T = if" U
rename kinds.kl "twice(3" twice
rename kinds.kl "Vec.new" V
rename kinds.kl "new()" make
rename kinds.kl "u32\n}" int
rename kinds.kl "T = if" fn
rename kinds.kl "T = if" 9x
rename kinds.kl "T = if" "a b"
rename cap.kl "y: u32" x
rename cap.kl "x: u32" y
rename cap.kl "g(p: Pair" f
rename cap.kl "left: u32" l
shutdown
