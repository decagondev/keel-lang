# page(7)

<!-- test-context
fn helper() -> u32 = 1

<!-- test: check W1 -->
```keel
fn uses() -> u32 = helper()
```
