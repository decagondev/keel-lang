# sample(7)

An untagged fragment is not a test:

```keel
let x = 1
```

<!-- test: run W1 -->
```keel
fn main() {}
```

Some prose between examples.

<!-- test: fail:V0003 W1 -->
```keel
fn add(a: u32, b: u32) -> u32 {
    a + b
}
```

<!-- test: check W2 -->
```keel
fn max_of(a: &[i32]) -> i32
    requires a.len > 0
= a[0]
```
