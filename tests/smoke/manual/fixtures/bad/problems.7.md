# Every way a tag can be wrong

<!-- test: chek W1 -->
```keel
fn a() {}
```

<!-- test: check -->
```keel
fn b() {}
```

<!-- test: check W1 -->

```keel
fn c() {}
```

<!-- test: fail:V0999 W1 -->
```keel
fn d() {}
```

<!-- test: run W1 -->
```sh
keel run
```

<!-- test: check W3 -->
```keel
fn never_closed() {}
