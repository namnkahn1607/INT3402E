# C/C++ Subset to RV32IM Compiler

- **Repository:** <https://github.com/namnkahn1607/INT3402E>
- **Authors:**
  - Nguyen Le Nam Khanh — `24021530`
  - Nguyen Bao Minh — `24021569`

---

## 1. Compiler Architecture

The compiler translates a restricted, function-free C/C++ subset into 32-bit RISC-V assembly with integer multiplication and division (`RV32IM`) for Linux user-space execution. Compilation proceeds through a linear multi-pass pipeline, with a shared diagnostic engine collecting errors and contextual notes across stages. The driver halts before semantic analysis if syntax errors occurred (since panic-mode recovery drops malformed statements) and halts before IR lowering if semantic errors occurred (since lowering assumes valid AST type annotations).

```mermaid
flowchart LR
    SRC["C/C++ Subset Source"] --> LEX["Lexer"]
    LEX --> PAR["Parser"]
    PAR --> SEM["Semantic Analysis"]
    SEM --> LOW["AST-to-TAC Lowering"]
    LOW --> OPT["TAC Optimization (Optional)"]
    OPT --> CG["RV32IM Codegen"]
    TAC["Standalone .tac Input"] --> RD["TAC Reader"]
    RD --> CG
    CG --> OUT["RISC-V Assembly / QEMU Execution"]
```

### Supported C/C++ Subset Grammar (BNF)

```bnf
<translation-unit> -> <statement-list> EOF

<block>            -> "{" <statement-list> "}"

<statement-list>   -> <statement> <statement-list> | epsilon

<statement>        -> <declaration> ";"
                    | <assignment> ";"
                    | <print-statement> ";"
                    | <if-statement>
                    | <do-statement>
                    | <for-statement>
                    | <block>

<declaration>      -> <type> ID <initializer>

<type>             -> "int" | "bool"

<initializer>      -> "=" <expression> | epsilon

<assignment>       -> ID "=" <expression>

<print-statement>  -> "print" "(" <expression> ")"

<if-statement>     -> "if" "(" <expression> ")" <block> <else-part>

<else-part>        -> "else" <block> | epsilon

<do-statement>     -> "do" <block> "while" "(" <expression> ")" ";"

<for-statement>    -> "for" "(" <for-initializer> ";" <expression> ";"
                      <assignment> ")" <block>

<for-initializer>  -> <declaration> | <assignment>

<expression>       -> <equality>

<equality>         -> <comparison> <equality-part>

<equality-part>    -> "==" <comparison> | epsilon

<comparison>       -> <addition> <comparison-part>

<comparison-part>  -> ">" <addition>
                    | ">=" <addition>
                    | epsilon

<addition>         -> <term> <addition-tail>

<addition-tail>    -> "+" <term> <addition-tail> | epsilon

<term>             -> <factor> <term-tail>

<term-tail>        -> "*" <factor> <term-tail> | epsilon

<factor>           -> ID
                    | INTEGER
                    | "true"
                    | "false"
                    | "(" <expression> ")"
```

Grammar restrictions: assignments are statements rather than general expressions; `for` loops require all three header clauses; comparison and equality operators cannot be chained without parentheses; and control-flow bodies require braces `{}`.

---

## 2. Symbol Table

Lexical name resolution and shadowing are managed by `sema::ScopeStack`, which maintains a stack of scope tables mapping identifier names to their active variable declarations (`ast::VarDecl`) and initialization status. Lookups scan from the innermost scope outward, so inner declarations naturally shadow outer ones.

Two language invariants shape the scope stack design:

```mermaid
flowchart TD
    S0["Scope 0: File Scope"] --> S1["Scope 1: for Header Scope (holds loop initializer i)"]
    S1 --> S2["Scope 2: for Body Scope (is_control_body = true; checks Scope 2 and Scope 1)"]
    S2 --> S3["Scope 3: Nested Block Scope (is_control_body = false; checks Scope 3 only)"]
```

- **`for`-loop scoping (`is_control_body`):** A `for` statement opens a header scope for its initializer (keeping the loop variable alive across condition, step, and body) and marks the loop body's block scope with `is_control_body = true`. When declaring a variable, a control-body scope checks both itself and its immediate parent header scope, rejecting `for (int i = 0; 2 > i; i = i + 1) { int i = 1; }` as a redeclaration while permitting `for (int i = 0; 2 > i; i = i + 1) { { int i = 1; } }` as valid nested shadowing.
- **Self-referencing initializers:** Before checking a declaration's initializer expression, the symbol is inserted into the current scope marked as initializing. Consequently, `int x = x + 1;` shadows any outer `x` immediately and is diagnosed as using `x` within its own initializer.

---

## 3. Semantic Rules

Semantic analysis performs a single walk over the AST, resolving each identifier reference to its `VarDecl`, validating types and literal ranges, and annotating expression nodes in place with their resolved types and integer values.

### Type and Constraint Summary

| Construct | Semantic Constraint | Resulting Type |
| :--- | :--- | :--- |
| Integer literal | Base-10 value in `[0, 2147483647]`; no multi-digit leading zero | `int` |
| Boolean literal (`true`, `false`) | Always valid | `bool` |
| Identifier reference | Must be declared in an enclosing scope and not currently initializing | Declared variable type |
| `+`, `*` | Both operands must be `int` | `int` |
| `>`, `>=` | Both operands must be `int` | `bool` |
| `==` | Both operands must have the exact same type (`int` or `bool`) | `bool` |
| `-`, `/`, `<`, `<=`, `!=` | Rejected explicitly as unsupported operators | Error |
| Variable declaration | Unique in scope; if initialized, initializer type must match variable type | — |
| Assignment | Target must be declared; RHS type must match target type | — |
| `if`, `do-while`, `for` conditions | Condition expression must have type `bool` | — |
| `print(expr)` | Argument expression must be well-typed (`int` or `bool`) | — |

### Key Semantic Policies

- **Strict typing:** Implicit conversions between `int` and `bool` are prohibited everywhere (e.g., `int x = true;` and `if (1) { ... }` are errors).
- **Literal validation:** Multi-digit leading-zero literals (such as `07`, while keeping `0` valid) and values exceeding `2147483647` are rejected. Invalid integer literals still retain type `int` on the AST so enclosing arithmetic does not emit spurious type-mismatch cascades.
- **Error poisoning:** When a subexpression fails semantic checking, its resolved type becomes empty, suppressing redundant mismatch errors on enclosing operators and assignments while still checking sibling operands to collect independent errors in one pass.
- **Redeclaration handling:** On redeclaration, an error is reported alongside a note pointing to the previous declaration, the original binding is preserved, and the duplicate's initializer is still checked.
- **`do-while` scoping:** The loop body scope closes before the `while (...)` condition is analyzed, so variables declared inside the body are out of scope in the condition.

---

## 4. TAC Representation

### Value Model & Type Erasure

Three-Address Code (TAC) is a flat, untyped intermediate representation over signed 32-bit two's-complement integers (`int32_t`, `[-2147483648, 2147483647]`):

- **Boolean erasure:** `false` lowers to `0` and `true` to `1`; comparisons (`eq`, `gt`, `ge`) write exact `0` or `1`; conditional branches (`ifFalse`, `ifTrue`) test zero vs. nonzero.
- **Wrap-around arithmetic:** `add` and `mul` compute 32-bit two's-complement wrap-around ($\bmod\, 2^{32}$), matching RV32IM hardware behavior.
- **`print` output:** `print <val>` writes the signed decimal representation of `<val>` followed by a newline (`true` prints `1`, `false` prints `0`).

### Disjoint Lexical Namespaces & Alpha-Renaming

Every TAC token class is lexically disjoint so line-oriented parsing requires no lookahead ambiguity:

| Token | Pattern | Examples | Role |
| :--- | :--- | :--- | :--- |
| `VAR` | `[A-Za-z]+[0-9]*\.[0-9]+` | `x.1`, `x.2`, `t0.1` | Alpha-renamed source variables |
| `TEMP` | `t[0-9]+` | `t0`, `t1` | Compiler temporaries |
| `LABEL` | `L[0-9]+` | `L0`, `L1` | Branch target labels |
| `INT` | `-?[0-9]+` | `0`, `42`, `-2147483648` | Signed 32-bit integer literals |
| Keywords | `add`, `mul`, `eq`, `gt`, `ge`, `goto`, `ifFalse`, `ifTrue`, `print` | `ifFalse` | Opcodes and control keywords |

During lowering, **every** variable declaration is unconditionally renamed to `<name>.<unique_id>`. This eliminates all lexical scoping downstream and prevents source identifiers like `t0`, `L0`, or `add` from colliding with TAC temporaries, labels, or keywords.

### Formal Textual Grammar (BNF)

Each line holds at most one `<item>` with whitespace-separated tokens, `:` attached directly to `LABEL`, and `#` starting line comments.

```bnf
<program>     ::= <line-list> EOF
<line-list>   ::= <line> <line-list> | epsilon
<line>        ::= <opt-ws> <item> <opt-ws> <opt-comment> <line-end>
                | <opt-ws> <opt-comment> <line-end>
<item>        ::= <label-def> | <copy-inst> | <binop-inst>
                | <goto-inst> | <cond-goto> | <print-inst>
<label-def>   ::= LABEL ":"
<copy-inst>   ::= <dst> "=" <val>
<binop-inst>  ::= <dst> "=" <binop> <val> <val>
<binop>       ::= "add" | "mul" | "eq" | "gt" | "ge"
<goto-inst>   ::= "goto" LABEL
<cond-goto>   ::= "ifFalse" <val> "goto" LABEL
                | "ifTrue"  <val> "goto" LABEL
<print-inst>  ::= "print" <val>
<dst>         ::= VAR | TEMP
<val>         ::= VAR | TEMP | INT
```

### Instruction Set & Well-Formedness Rules

| Form | Semantics |
| :--- | :--- |
| `L0:` | Defines branch target `L0` at the next instruction (or program end) |
| `dst = v` | Copies `val(v)` into slot `dst` |
| `dst = add a b`, `mul a b` | Computes `wrap32(val(a) + val(b))` or `wrap32(val(a) * val(b))` |
| `dst = eq a b`, `gt a b`, `ge a b` | Writes `1` if `val(a) == / > / >= val(b)`, else `0` |
| `goto L0` | Unconditional jump to `L0` |
| `ifFalse v goto L0`, `ifTrue v goto L0` | Jumps to `L0` if `val(v) == 0` or `val(v) != 0` respectively |
| `print v` | Prints `val(v)` as signed decimal + newline |

Well-formed TAC guarantees: unique label definitions, resolved branch targets, 32-bit literal bounds, implicit 4-byte slot allocation for every referenced `VAR`/`TEMP`, safe self-aliasing (`x.1 = add x.1 1` reads operands before writing `dst`), no reads from unwritten slots on any dynamic path, and clean exit with status `0` upon falling off the end of the program.

---

## 5. AST to TAC Lowering

Lowering performs a single recursive pass over the semantically annotated AST. Each `VarDecl` pointer is mapped to a unique monotonic `VAR` ID (naturally separating shadowed variables of the same name), while temporaries (`t0`, `t1`, ...) and labels (`L0`, `L1`, ...) use program-wide monotonic counters.

- **Expressions:** Integer and boolean literals lower directly to `INT` constants (`true -> 1`, `false -> 0`) without temporary copies. Identifier references resolve to their renamed `VAR`. Binary expressions lower `lhs` then `rhs` and emit a binary instruction into a fresh `TEMP`.
- **Statements:** Uninitialized declarations emit `x.k = 0` to guarantee no uninitialized reads; initialized declarations lower their initializer *before* registering the variable. Control-flow constructs follow canonical templates:

| Statement | Lowered TAC Template |
| :--- | :--- |
| `if (c) { then }` | `<c -> t>; ifFalse t goto L0; <then>; L0:` |
| `if (c) { then } else { alt }` | `<c -> t>; ifFalse t goto L0; <then>; goto L1; L0:; <alt>; L1:` |
| `do { body } while (c);` | `L0:; <body>; <c -> t>; ifTrue t goto L0` |
| `for (init; c; step) { body }` | `<init>; L0:; <c -> t>; ifFalse t goto L1; <body>; <step>; goto L0; L1:` |

### Example: C/C++ Subset to TAC

```cpp
int x = 1 + 2 * 3;
if (x >= 7) {
    int x = 10;
    print(x);
}
for (int i = 0; 2 > i; i = i + 1) {
    x = x + 1;
}
print(x);
```

```text
t0 = mul 2 3
t1 = add 1 t0
x.1 = t1
t2 = ge x.1 7
ifFalse t2 goto L0
x.2 = 10
print x.2
L0:
i.3 = 0
L1:
t3 = gt 2 i.3
ifFalse t3 goto L2
t4 = add x.1 1
x.1 = t4
t5 = add i.3 1
i.3 = t5
goto L1
L2:
print x.1
```

---

## 6. Optimization Passes

The optional TAC-to-TAC optimizer performs conservative, intra-basic-block transformations without constructing a CFG or introducing new opcodes. It preserves observable behavior—the exact `print` output sequence, termination behavior, and exit code `0`—and never deletes or reorders `print` instructions or removes loop cycles.

```mermaid
flowchart LR
    IN["TAC Input"] --> PA["Pass A: Constant & Branch Folding"]
    PA --> PB["Pass B: Local CFG Cleanup"]
    PB --> PC["Pass C: Dead Instruction Elimination"]
    PC --> PD["Pass D: Copy Fusion"]
    PD --> CHK{"Any pass changed?"}
    CHK -->|"Yes"| PA
    CHK -->|"No"| OUT["Optimized TAC"]
```

- **Pass A — Constant Propagation, Folding & Branch Folding:** Scans linearly with a map of known slot constants, **clearing the map at every label** so loops and merge points remain safe without CFG analysis. For each instruction, it substitutes known constant operands, folds constant binary expressions (with 32-bit wrap-around), applies algebraic identities (`add x 0`, `mul x 1`, `mul x 0`, `eq/gt/ge x x`), removes self-copies (`x = x`), and simplifies constant conditional branches to `goto` or deletion before updating the destination's constant state.
- **Pass B — Local Control-Flow Cleanup:** Repeats until local fixpoint in `unreferenced-labels -> unreachable-code -> jump-to-next -> unreferenced-labels` order, deleting unreachable instructions after `goto`, removing `goto L` when `L:` immediately follows, and pruning unreferenced labels.
- **Pass C — Dead Pure-Instruction Elimination:** Computes global operand read counts across the program and iteratively deletes copy or binary instructions whose destination has zero reads. Dead self-updating cycles (`i = add i 1` with no external readers) retain a read count of 1 and survive without liveness analysis.
- **Pass D — Adjacent Copy Fusion:** Rewrites adjacent `t = <rhs>; x = t` into `x = <rhs>` whenever `t` is read only once in the entire program and `x != t`, including chaining across consecutive copies and self-aliasing updates (`x.1 = add x.1 1`).

**Termination:** Defining $\Phi = I + B + N$ (total items $I$, binary/conditional instructions $B$, and non-literal operand occurrences $N$), every rewrite across Passes A–D leaves $(I, B, N)$ non-increasing and strictly reduces $\Phi$ by at least 1, guaranteeing fixpoint convergence within at most $4I_0 + 1$ rounds even on long chains of dependent conditionals.

### Example: Optimization Effect

Applying Passes A–D to the lowered TAC from Section 5 converges in two rounds (one transforming round plus one verification round):

```text
x.1 = 7
print 10
i.3 = 0
L1:
t3 = gt 2 i.3
ifFalse t3 goto L2
x.1 = add x.1 1
i.3 = add i.3 1
goto L1
L2:
print x.1
```

Constant folding evaluates `1 + 2 * 3` to `7` and `x >= 7` to `1`, deleting `ifFalse 1 goto L0` and propagating `10` directly into `print 10`; Pass B removes the unreferenced `L0:`; Pass C eliminates dead `t0`, `t1`, `t2`, and `x.2`; and Pass D fuses `t4`/`t5` into `x.1 = add x.1 1` and `i.3 = add i.3 1`.

---

## 7. Codegen (RV32IM)

The back end translates TAC directly into RV32IM assembly for Linux user-space execution, emitting either an assembly body (`.text` and `.bss`) or a standalone executable image (adding `.option norelax` for PC-relative addressing without `gp`, `_start`, exit syscall, and `__print_int`).

### Basic-Block Partitioning, Register Allocation & Storage

TAC instructions are partitioned into maximal straight-line basic blocks split at every label and after every branch. Within each block, a local **Belady (farthest-next-use)** allocator manages four temporary registers (`t3`–`t6`) caching variable and temporary slots:

- `t0` and `t1` are reserved as literal scratch registers (`li`), and `t2` is reserved for PC-relative slot addresses (`lla`) and long jumps.
- Before generating a block, an access pre-pass records reads and writes per slot. On eviction, clean registers are preferred over dirty ones at ties, and a subsequent write to the same slot treats its prior value as dead.
- Dirty registers are written back lazily on eviction, at block ends, before `goto`/conditional branches (with the branch operand read before flushing so its register remains valid), and before `call __print_int`.
- 4-byte aligned `.bss` storage slots (`.Lslot_var_<name>.<id>`, `.Lslot_temp_<id>`) are emitted **lazily** only for slots that actually incur a memory load or dirty spill.

### Instruction Selection

| TAC Instruction | RV32IM Sequence | Notes |
| :--- | :--- | :--- |
| `L0:` | `.L0:` | Assembler label |
| `dst = imm` / `dst = src` | `li rd, imm` / `mv rd, rs` | `mv` omitted if `rd == rs` |
| `dst = add a b` / `mul a b` | `add rd, rs1, rs2` / `mul rd, rs1, rs2` | Native 32-bit wrap-around |
| `dst = eq a b` | `xor rd, rs1, rs2; seqz rd, rd` | Produces exact `0` or `1` |
| `dst = gt a b` | `slt rd, rs2, rs1` | Swapped operands (`b < a`) |
| `dst = ge a b` | `slt rd, rs1, rs2; xori rd, rd, 1` | Negated `a < b` |
| `goto L0` | `<flush>; jump .L0, t2` | Far jump (`auipc` + `jalr`) |
| `ifFalse v goto L0` | `<read v>; <flush>; bnez rs, 1f; jump .L0, t2; 1:` | Short inverted branch over far jump |
| `ifTrue v goto L0` | `<read v>; <flush>; beqz rs, 1f; jump .L0, t2; 1:` | Avoids $\pm 4\text{ KiB}$ B-type range limit |
| `print v` | `<read v into a0>; <flush>; call __print_int` | Literals load directly into `a0` |

### Runtime `__print_int` & Execution

The runtime helper `__print_int` formats `a0` into a 16-byte stack buffer using unsigned division and remainder (`divu`/`remu` by `10`) after negating negative inputs, ensuring `INT_MIN` (`-2147483648`) prints accurately without signed overflow, prepends `'-'` when negative, and emits the buffer to `stdout` via Linux syscall `64` (`write`). Standalone execution assembles and links with `llvm-mc` and `ld.lld`, then runs the resulting binary under `qemu-riscv32`.

### Example: TAC to RV32IM Loop Body

```text
L1:
t3 = gt 2 i.3
ifFalse t3 goto L2
x.1 = add x.1 1
i.3 = add i.3 1
goto L1
L2:
```

```asm
.L1:
    li t0, 2
    lla t2, .Lslot_var_i.3
    lw t3, 0(t2)
    slt t4, t3, t0
    lla t2, .Lslot_temp_3
    sw t4, 0(t2)
    bnez t4, 1f
    jump .L2, t2
1:
    lla t2, .Lslot_var_x.1
    lw t3, 0(t2)
    li t1, 1
    add t3, t3, t1
    lla t2, .Lslot_var_i.3
    lw t4, 0(t2)
    li t1, 1
    add t4, t4, t1
    lla t2, .Lslot_var_x.1
    sw t3, 0(t2)
    lla t2, .Lslot_var_i.3
    sw t4, 0(t2)
    jump .L1, t2
.L2:
```
