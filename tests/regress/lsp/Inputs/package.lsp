# keel-lsp(1) What it compiles: a package's modules from disk, an open one from the editor; a
# file outside src/ alone; a bad keel.toml; closing a file reads it from disk again.
init
open pkg/src/main.kl
proof pkg/src/main.kl
definition pkg/src/main.kl "one()"
rename pkg/src/main.kl "one()" uno
rename pkg/src/main.kl "{one}"+1 uno
diags
write pkg/src/util/nums.kl "pub fn one() -> u32 = true\n"
replace pkg/src/main.kl "let x" "let xx"
diags
replace pkg/src/main.kl "use util.nums.{one}" "use util.nums.{one, two}"
diags
open pkg/loose.kl
definition pkg/loose.kl "main"
write pkg/keel.toml "[package]\nnam = 1\n"
replace pkg/src/main.kl "let xx" "let x"
diags
write pkg/keel.toml "[package]\nname = \"pkg\"\nversion = \"0.1.0\"\n"
write pkg/src/util/nums.kl "pub fn one() -> u32 = 1\n"
replace pkg/src/main.kl "let x" "let xx"
diags
proof pkg/src/main.kl
close pkg/src/main.kl
diags
shutdown
