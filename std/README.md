# std/

The standard library, written in Keel. Specified in [manual/std.3.md](../manual/std.3.md). Every public function has a contract, and the target is under 5% trusted lines. First ticket: KEEL-094 (std.io print), then KEEL-090.

Each `std/<name>.kl` is module `std.<name>`, embedded in the compiler and loaded when a program imports it (KEEL-096). Written so far: `spec.kl` (std.spec(3)), and the prelude's `option.kl` and `result.kl` (Option's and Result's methods, loaded into every program).
