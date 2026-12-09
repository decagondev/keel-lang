---
title: std.str(3)
section: manual
man: "3"
summary: UTF-8 text views, proven slicing and decoding, and proven number parsing.
---

# std.str(3)

## NAME

std.str: UTF-8 text views, proven slicing and decoding, and proven number parsing

**Available:** W6 (KEEL-093)

## SYNOPSIS

```keel
use std.str
use std.str.{parse_u32, ParseError}
```

## DESCRIPTION

A `str` is a view of bytes that are valid UTF-8. A string literal is a `str`, and so is every value of type `str`: the only ways to make one are a literal, slicing a `str` at character boundaries, `str.from_utf8`, which checks, and `StrBuf.as_str`. Because a `str` is a reference, it is second-class (keel-ownership(7)). To keep text in a struct, own it in a `StrBuf`.

## WHAT THE PROVER KNOWS

To the prover a `str` is its bytes, as a `&[u8]` is (keel-types(7)):

- **`s.len`** is its length in bytes;
- **`s[i]`** is byte `i`, a `u8`, with the bounds obligation V0004;
- **`s[i..j]`** is the `str` of bytes `i` to `j`, with two obligations:
  - V0004 for `i <= j <= s.len`;
  - **V0016** for `i` and `j` being character boundaries, so the slice is valid UTF-8 too;
- **`seq.of(s)`** is its bytes as a `seq<u8>`, for specifications.

**Every `str` is valid UTF-8,** and the prover knows it: `utf8(seq.of(s))` holds for every `s: str`, with no assumption to write. A proof about text may rely on it. For example, a byte of `s` that is not a continuation byte begins a whole character, and that character's bytes are all in `s`.

**std.str's specifications are opaque outside it** until revealed, as other modules' are (keel-modules(7)). Contracts that mention them still prove from one another: `is_boundary(s, i)` in a loop invariant, kept by `char_len`, needs no `reveal`. To reason about what one means, write `reveal is_decimal` (or the name it was imported as) in the function. `is_boundary` is the exception: the prover always knows what it means, so a slice proves wherever `is_boundary` holds at both ends.

In specifications, `s[i..j]` is a `str` too, and makes no obligation. Out of bounds or off a boundary, it is some `str` nobody knows anything about, as an index out of bounds is some value (keel-spec(7)).

## SPECIFICATIONS

```keel
pub spec fn is_cont(b: u8) -> bool = b >= 0x80 && b < 0xC0
```

A continuation byte, `10xxxxxx`: never the first byte of a character.

```keel
pub spec fn width(b: u8) -> int
```

The length of the character a first byte `b` begins: 1 for `0x00` to `0x7F`, 2 for `0xC2` to `0xDF`, 3 for `0xE0` to `0xEF`, 4 for `0xF0` to `0xF4`, and 0 for any other byte, which begins no character.

```keel
pub spec fn utf8(b: seq<u8>) -> bool
```

Valid UTF-8 (RFC 3629), with no overlong forms, surrogates or values above `0x10FFFF`. Every byte that is not a continuation byte begins a character: `width` gives its length, its continuation bytes follow, a continuation byte follows nothing else, and the second byte is restricted after `0xE0`, `0xED`, `0xF0` and `0xF4`.

```keel
pub spec fn is_boundary(s: str, i: int) -> bool = i == s.len || (0 <= i && i < s.len && !is_cont(s[i]))
```

Where a character begins, or the end. Because `s` is valid UTF-8, a slice between two boundaries is valid UTF-8 as well.

```keel
pub spec fn decode(s: str, i: int) -> int
```

The code point of the character at boundary `i`, from its bytes: `s[i]` alone, or the low bits of `s[i]` followed by six bits from each continuation byte. It is below `0x110000` and is not a surrogate (`0xD800` to `0xDFFF`).

```keel
pub spec fn is_decimal(s: str) -> bool = s.len > 0 && forall i in 0..s.len: is_digit(s[i])
pub spec fn decimal_prefix(s: str, n: int) -> int
pub spec fn decimal_value(s: str) -> int = decimal_prefix(s, s.len)
```

The number the first `n` digits denote: `decimal_prefix(s, 0)` is 0, and each further digit `d` makes the value `10 * v + d`. Leading zeros are allowed: `"007"` is 7.

```keel
pub spec fn is_signed_decimal(s: str) -> bool
pub spec fn signed_value(s: str) -> int
```

An optional `-` and then a decimal. `"-42"` is -42. `"+42"`, `"-"` and `""` are not signed decimals.

## API

### Bytes and comparison

```keel
pub fn bytes(s: str) -> &[u8]
    ensures result.len == s.len && forall i in 0..s.len: result[i] == s[i]
```

The bytes, as a slice. No copy is made.

```keel
pub fn from_utf8(b: &[u8]) -> Result<str, Utf8Error>
    ensures match result {
        Ok(s) => utf8(seq.of(b)) && s.len == b.len && forall i in 0..b.len: s[i] == b[i]
        Err(e) => !utf8(seq.of(b)) && e.valid_up_to <= b.len
    }
```

The bytes as a `str`, after checking them. `Utf8Error` is a struct, and its field `valid_up_to` is where the first invalid character begins.

```keel
pub fn eq(a: str, b: str) -> bool
    ensures result == (a.len == b.len && forall i in 0..a.len: a[i] == b[i])
pub fn starts_with(s: str, p: str) -> bool
    ensures result == (p.len <= s.len && forall i in 0..p.len: s[i] == p[i])
pub fn ends_with(s: str, p: str) -> bool
    ensures result == (p.len <= s.len && forall i in 0..p.len: s[s.len - p.len + i] == p[i])
```

`==` and `!=` on two strs compare their bytes too, in code as in contracts (`a == b` is `seq.of(a) == seq.of(b)`). `impl Eq for str` is `eq` (KEEL-128), so text can be compared where an `Eq` is wanted. A `str` can be compared and hashed (std.map(3)), but never stored in a struct, a `Vec` or a map (keel-ownership(7) rule 4): std.intern(3) owns text and gives it out by id.

### Searching

```keel
pub fn find(s: str, b: u8) -> Option<usize>
    ensures match result {
        Some(i) => i < s.len && s[i] == b && (forall j in 0..i: s[j] != b) &&
            (b < 0x80 ==> is_boundary(s, i) && is_boundary(s, i + 1))
        None => forall i in 0..s.len: s[i] != b
    }
```

The first byte `b`. An ASCII `b`, below `0x80`, is a whole character, so the position and the one after it are boundaries: `s[0..i]` and `s[i + 1..s.len]` prove.

```keel
pub fn find_str(s: str, p: str) -> Option<usize>
    ensures match result {
        Some(i) => matches(s, p, i) && is_boundary(s, i) && is_boundary(s, i + p.len) &&
            forall j in 0..i: !matches(s, p, j)
        None => forall i in 0..s.len - p.len + 1: !matches(s, p, i)
    }
```

The first place `p` occurs, where `matches(s, p, i)` is `i + p.len <= s.len && forall k in 0..p.len: s[i + k] == p[k]`. An empty `p` occurs at 0. Both ends of a match are boundaries, so `s[i..i + p.len]` makes no V0016. `split` and `split_once` are spelled with `find` or `find_str` and slicing:

```keel
match str.find(line, b'=') {
    Some(i) => { let key = line[0..i]; let value = line[i + 1..line.len] }
    None => {}
}
```

### Lemmas

```keel
pub lemma ascii(s: str, i: int)
    requires 0 <= i && i < s.len && s[i] < 0x80
    ensures is_boundary(s, i) && is_boundary(s, i + 1)
pub lemma sliced(s: str, i: int, j: int)
    requires 0 <= i && i <= j && j <= s.len && is_boundary(s, i) && is_boundary(s, j)
    ensures utf8(seq.of(s)[i..j])
pub lemma prefix_at_most(s: str, i: int)
    requires 0 <= i && i <= s.len
    ensures is_decimal(s) ==> decimal_value(s) >= decimal_prefix(s, i)
```

- `ascii`: an ASCII byte is a whole character.
- `sliced`: a slice at boundaries is valid UTF-8. This is why the prover may assume it of every `str` that slicing makes.
- `prefix_at_most`: a parser that stops early, because a number got too big, uses it to show that the whole number is too big too (examples/parse_u32.kl).

### Trimming

```keel
pub spec fn is_space(b: u8) -> bool = b == b' ' || b == b'\t' || b == b'\n' || b == b'\r'
pub fn trim_start(s: str) -> str
pub fn trim_end(s: str) -> str
pub fn trim(s: str) -> str
```

`s` without its leading ASCII whitespace, its trailing ASCII whitespace, or both. The contracts say exactly which slice of `s` the result is. For example, `trim`'s says there are `a <= b` such that `result` is `s[a..b]`, no byte before `a` or from `b` on is anything but whitespace, and, unless the result is empty, its first and last bytes are not whitespace.

### Characters

```keel
pub fn char_len(s: str, i: usize) -> usize
    requires is_boundary(s, i) && i < s.len
    ensures result == width(s[i]) && 1 <= result && result <= 4
    ensures i + result <= s.len && is_boundary(s, i + result)
pub fn char_at(s: str, i: usize) -> u32
    requires is_boundary(s, i) && i < s.len
    ensures result == decode(s, i) && result < 0x110000 && !(0xD800 <= result && result <= 0xDFFF)
```

The length and the code point of the character at a boundary. There is no iterator yet; a loop steps by `char_len`:

```keel
var i: usize = 0
while i < s.len
    invariant is_boundary(s, i) && i <= s.len
    decreases s.len - i
{
    let c = str.char_at(s, i)
    i += str.char_len(s, i)
}
```

### Numbers

```keel
pub enum ParseError { Empty, NotDigit, Overflow }
pub struct Utf8Error { pub valid_up_to: usize }

pub fn parse_u32(s: str) -> Result<u32, ParseError>
    ensures match result {
        Ok(v) => is_decimal(s) && v == decimal_value(s)
        Err(_) => !is_decimal(s) || decimal_value(s) > u32.MAX
    }
pub fn parse_u64(s: str) -> Result<u64, ParseError>    // likewise, with u64.MAX
pub fn parse_i64(s: str) -> Result<i64, ParseError>
    ensures match result {
        Ok(v) => is_signed_decimal(s) && v == signed_value(s)
        Err(_) => !is_signed_decimal(s) || signed_value(s) < i64.MIN || signed_value(s) > i64.MAX
    }
```

The number `s` spells, in decimal, and nothing else: no spaces, no `+`, no `_`. Trim first if needed. The error says why:
- `Empty` for `""` (or a lone `-`);
- `NotDigit` for any other byte;
- `Overflow` for a number out of range.

```keel
pub fn is_digit(c: u8) -> bool
    ensures result == (c >= b'0' && c <= b'9')
```

### StrBuf

```keel
pub struct StrBuf
```

A growable string that owns its bytes, which are a `Vec<u8>` (std.vec(3)). A `StrBuf` is valid UTF-8 at all times: that is its struct invariant.

```keel
pub fn StrBuf.new() -> StrBuf
pub spec fn view(&self) -> seq<u8>
pub fn len(&self) -> usize
pub fn push_str<A: Alloc>(&mut self, a: &mut A, s: str) -> Result<(), AllocError>
    ensures result.is_ok() ==> self.view() == old(self.view()) + seq.of(s)
    ensures result.is_err() ==> self.view() == old(self.view())
pub fn push_char<A: Alloc>(&mut self, a: &mut A, c: u32) -> Result<(), AllocError>
    requires c < 0x110000 && !(0xD800 <= c && c <= 0xDFFF)
pub fn as_str(&self) -> str
pub fn push_u64<A: Alloc>(&mut self, a: &mut A, n: u64) -> Result<(), AllocError>
    ensures match result {
        Ok(_) => self.view() == old(self.view()) + decimal(n)
        Err(_) => self.view() == old(self.view())
    }
pub fn push_i64<A: Alloc>(&mut self, a: &mut A, n: i64) -> Result<(), AllocError>
    ensures match result {
        Ok(_) => self.view() == old(self.view()) + signed_decimal(n)
        Err(_) => self.view() == old(self.view())
    }

pub spec fn decimal(n: int) -> seq<u8>         // n >= 0 in decimal: "0", "7", "42", no leading 0
pub spec fn decimal_digits(n: int) -> seq<u8>  // n's digits: none for 0; decimal(n) for n > 0
pub spec fn signed_decimal(n: int) -> seq<u8>  // decimal(n), after a '-' when n < 0
```

- **`push_str` and `push_char` append, or fail and change nothing.** `push_char` writes the character's UTF-8 encoding.
- **`push_u64` and `push_i64` append a number in decimal** (KEEL-110), or fail and change nothing. Their contracts say exactly which bytes. `decimal_digits(n)` is a recursive spec function: `decimal_digits(n / 10)` and then the last digit. `decimal(n)` is that for `n > 0`, and `"0"` for 0. A client that reveals both can know the bytes (`reveal decimal`, `reveal decimal_digits with fuel 3` for three digits). `i64.MIN` is written in full, `-9223372036854775808`.
- **`as_str` views the contents** for as long as the `StrBuf` is not changed.
- **The contracts state the contents as `self.view()`, a `seq<u8>`.**
- **Its memory is freed when it is dropped,** as a `Vec`'s is (std.vec(3)).

## EXAMPLES

<!-- test: check W6 -->
```keel
use std.str
use std.str.{parse_u32, ParseError, is_decimal, decimal_value}

/// The value of `key=value` when the key is `port`, if it is a number.
fn port(line: str) -> Option<u32> {
    match str.find(line, b'=') {
        Some(i) => {
            if !str.eq(line[0..i], "port") { return None }
            match parse_u32(str.trim(line[i + 1..line.len])) {
                Ok(v) => Some(v)
                Err(_) => None
            }
        }
        None => None
    }
}
```

## SEE ALSO

[keel-types(7)](keel-types.7.md), [keel-proving(7)](keel-proving.7.md), [std.vec(3)](std.vec.3.md), [std.slice(3)](std.slice.3.md), [keel-examples(7)](keel-examples.7.md)
