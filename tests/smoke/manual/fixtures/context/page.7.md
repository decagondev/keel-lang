# page(7)

<!-- test: check W1 -->
```keel
fn before() {}
```

<!-- test-context
fn helper() -> u32 = 1
-->

<!-- test: check W1 -->
```keel
fn uses() -> u32 = helper()
```
