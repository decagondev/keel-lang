# keel-lsp(1) Hover and Go to definition, over each kind of name.
init
open kinds.kl
hover kinds.kl "State.Closed"
hover kinds.kl "Closed(3"
hover kinds.kl "Open\n"
hover kinds.kl "left: 1"
hover kinds.kl "width()"
hover kinds.kl "Vec.new"
hover kinds.kl "new()"
hover kinds.kl "LIMIT\n    for"
hover kinds.kl "T = if"
hover kinds.kl "i in"
hover kinds.kl "twice(3"
hover kinds.kl "u32\n}"
hover kinds.kl "    let s"
definition kinds.kl "Vec.new"
definition kinds.kl "Open\n"
definition kinds.kl "width()"
definition kinds.kl "left: 1"
definition kinds.kl "LIMIT\n    for"
definition kinds.kl "inner = i"+8
definition kinds.kl "u32\n}"
definition kinds.kl "fn main"
shutdown
