# keel-lsp(1) Formatting: keel fmt's layout as one edit; none when it is formatted; refused on
# a syntax error, and on a comment keel fmt has no place for (F0001).
init
open fmt.kl
format fmt.kl
set fmt.kl "fn main() {}\n"
format fmt.kl
set fmt.kl "fn main( {}\n"
format fmt.kl
set fmt.kl "fn f(a: u32, // why\n     b: u32) {}\n"
format fmt.kl
shutdown
