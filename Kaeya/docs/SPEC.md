# Kaeya 0.3 — implemented language specification

This file documents the **implemented subset**, rather than asserting planned features work. Whitespace is semantic: consecutive indented lines form suites, and each nonempty physical line is one statement. A terminal `:` opens a suite. Tabs are rejected in leading indentation; arbitrary consistent space depths can be nested. A `#` starts a line comment; `##` toggles multiline-comment mode until the next `##`, even across lines. Semicolons are not part of the grammar.

## Grammar (informative EBNF)

```ebnf
program       = { statement } EOF ;
statement     = function | external | let | alias | assignment | counter
              | conditional | while | for | return | break | continue | pass | expression_stmt ;
function      = ("fn" | "routine") name "(" [parameters] ")" ["->" type] ":" suite ;
external      = "extern" "fn" name "(" [parameters] ")" ["->" type] NEWLINE ;
parameters    = parameter {"," parameter} ;
parameter     = name [":" type] ;
let           = "let" name [":" type] "=" expression NEWLINE ;
counter       = "counter" name [":" "int"] "=" expression NEWLINE ;
alias         = "alias" name "=" name NEWLINE ;
assignment    = name "=" expression NEWLINE ;
conditional   = "if" expression ":" suite ["else" ":" suite] ;
while         = "while" expression ":" suite ;
for           = "for" name "in" (range_call | range_expression) ":" suite ;
range_call    = "range" "(" expression ["," expression ["," expression]] ")" ;
range_expression = expression ".." expression ;
return        = "return" [expression] NEWLINE ;
break         = "break" NEWLINE ;
continue      = "continue" NEWLINE ;
pass          = "pass" NEWLINE ;
expression_stmt = expression NEWLINE ;
suite         = NEWLINE INDENT statement {statement} DEDENT ;
expression    = literal | name | "(" expression ")" | unary | binary | call ;
call          = name "(" [expression {"," expression}] ")" ;
unary         = ("-" | "+" | "not") expression ;
binary        = expression binary_operator expression ;
```

Actual Pratt precedence, **low → high**: `or`, `and`, `== !=`, `< > <= >=`, `..`, `+ -`, `* / // %`, unary `- + not`, `**`. Exponentiation associates to the right. Some unusual combinations need explicit parentheses; `..` is only legal inside a `for` statement. There is currently no `else if` chain beyond one `elif` parser branch; prefer nesting.

## Runtime values and types

| Type | Implementation | Notes |
|---|---|---|
| `int` | LLVM `i64` | Signed 64-bit, UB on `nsw` overflow |
| `i32` | LLVM `i32` | Native C `int` on supported ABIs; narrowing is truncating |
| `float` | LLVM `double` | Binary64; IEEE-like by default, fast math optional |
| `bool` | LLVM `i1` | Boolean |
| `str` | LLVM `ptr` | Byte-oriented, NUL-terminated; UTF-8 conventions |
| `ptr` | LLVM `ptr` | Raw memory address |
| `any` | LLVM `%Val = {i64, i64}` | tag + 64-bit payload |
| `null` | tag zero | Falsy |
| `void` | LLVM `void` | Function result only |

Tag numbers: 0 null, 1 int, 2 float, 3 bool, 4 str, 5 ptr. `any` is used for unannotated function parameters and locals that are rebound across distinct static types. A variable holding only `int` values typically lowers to native `i64` unboxed storage. Type annotations are fixed for the binding. The compiler uses forward type propagation and a fixed-point pass, followed by bounded call-site specialization when an argument is statically known and concrete. Generic versions remain callable.

Variable scope is **whole function**: block-local declarations are still accessible later in that function, and names are preallocated and zero-initialized, rather than having distinct lexical scopes per suite. Redeclaration of a name in the same function is an error. Top-level declarations belong to the generated top-level entry and cannot be referred to by a separate function. `alias y = x` resolves to `x`'s storage and propagates all reads and assignments accordingly. There are no general-purpose borrowed references or pointer alias-provenance annotations yet.

## Arithmetic and operators

`+`, `-`, `*` use unboxed `i64`/`double` when the types are known. `/` on numeric values is double division. `//` truncates integer quotients toward zero. `%` returns integer remainder for integer operands. `**` performs integer or double power. Relational operators return bool. `and`/`or` short-circuit. Dynamic operations check tags and fall back to runtime helpers. Dynamic strings can be compared lexicographically or concatenated with `+`; concatenations use the managed-string pool.

`add nsw`, `sub nsw`, and `mul nsw` mean signed overflow becomes LLVM poison; subsequent observable use can have undefined behavior. Integer `sdiv`/`srem` on zero or signed-minimum divided by -1 are undefined. `fptosi` outside the representable target range is undefined. Raw memory operations are not bounds checked; use-after-free, invalid addresses and mismatched access can trigger undefined behavior. `assume(false)` establishes an invalid optimization assumption and leads to UB. **There is no memory safety guarantee** in this edition. The `kya_binary` dynamic helper reports certain type and arithmetic errors at runtime; these are not guarantees for unboxed operations.

## Loops and mutation

`range(end)` starts at zero; `range(start,end[,step])` starts at the explicit bound. The stop value is exclusive. The `..` operator forms the zero-to-exclusive-end style with explicit start (`start..end`). Stop and step are re-evaluated per iteration, intentionally making ranges mutable through their referenced bindings. A zero step, a moving bound that never converges, or integer overflow may cause undefined/unbounded behavior. `break` and `continue` work in nested loops.

## Intrinsics (implemented)

| Builtin | Signature | Semantics |
|---|---|---|
| `print` | `any -> void` | Prints value and newline |
| `write` | `any -> void` | Prints without newline |
| `clock_ns` | `() -> int` | Monotonic ns where supported (wall-clock fallback otherwise) |
| `swap` | `(name, name) -> void` | Exchanges equal-storage-type locals, including aliases |
| `alloc` | `(int) -> ptr` | Raw heap allocation, nonzero allocation for size 0 |
| `free` | `(ptr) -> void` | Raw free; not automatic |
| `offset` | `(ptr, int) -> ptr` | Byte offset pointer arithmetic |
| `load_i64` | `(ptr) -> int` | Native 8-byte load (align 1) |
| `store_i64` | `(ptr,int) -> void` | Native 8-byte store (align 1) |
| `vacuum` | `() -> int` | Explicit thread-local managed-string sweep; reclaimed bytes |
| `gc_objects` | `() -> int` | Count of current thread's managed string objects |
| `gc_bytes` | `() -> int` | Count of current thread's managed string bytes |
| `arena_new` | `(int) -> ptr` | Create chunked arena with initial capacity |
| `arena_alloc` | `(ptr,int) -> ptr` | Aligned bump allocation from arena |
| `arena_reset` | `(ptr) -> void` | Release chunks; invalidate all pointers into arena |
| `arena_drop` | `(ptr) -> void` | Reset and release arena handle |
| `arena_used` | `(ptr) -> int` | Requested bytes in arena since reset |
| `assume` | `(bool) -> void` | LLVM `llvm.assume`; false is UB |
| `expect` | `(bool,bool) -> bool` | LLVM branch-likelihood hint |
| `guard_hits` | `() -> int` | Thread-local successful numeric guard dispatches |
| `guard_misses` | `() -> int` | Thread-local generic fallback dispatches after failed guards |
| `unreachable` | `() -> void` | Emits LLVM `unreachable` (UB if executed) |

The vacuum collector has thread-local root stacks for `any`/`str` locals and protects SSA temporaries produced by string-capable operations or calls using statement-lifetime root slots. It traces only managed concatenated strings; arbitrary aggregates and pointers into managed objects, automatic concurrent collection and thread-to-thread transfer barriers remain unimplemented. Arena and `alloc/free` pointers are non-managed and can become dangling after `reset`, `drop` or `free`.

## Lowering and KA-HX/0.3

```text
.kya source
  → space-aware lexer → parser → optional DOT lattice-graph AST
  → inferred types / bounded call-site variant cloning
  → KA-HX/0.2 bootstrap typed SSA functions and CFG + independent optimization
  → KA-HX/0.3 target-neutral typed operations, verification and .khex serialization
  → standalone .khex assembler → LLVM IR backend → Clang native code/link
```

KA-HX/0.3 is a typed, target-neutral operation graph with a validated, loadable `.khex` module representation. The `.khex` file can be compiled without `.kya` source using `kaeya assemble`. The previous 0.2 optimizer still uses LLVM-shaped bootstrap payloads before conversion to neutral operations, so direct source-AST-to-neutral emission is not yet complete. See [KA-HX.md](KA-HX.md).

Specialization includes concrete call-site variants (up to eight per generic function and 48 globally) and separate, bounded runtime numeric guards. A guarded `any` argument dispatches to an ahead-of-time exact `i64` or `f64` variant; failed guards call the original generic function. There is no JIT, stack deoptimization or dynamic speculative recompilation. `--no-specialize` disables both mechanisms; `--no-hx-opt` disables first-party bootstrap optimizer passes while preserving SSA verification.

The runtime and native paths still intentionally allow UB for `nsw` overflow, invalid native pointer access, false `assume`, and unsupported coercions; Kaeya does not provide automatic memory safety. Threaded execution and cross-thread managed-memory transfer are not yet specified.
