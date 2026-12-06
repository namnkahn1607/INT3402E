# TAC Optimization Specification (Tier 1: Intra-Basic-Block)

## 1. Purpose and Scope

This document specifies the optional middle-end optimizer that transforms TAC into smaller, equivalent TAC. It is a **TAC → TAC** pass pipeline defined entirely against `docs/TAC.md`; it never touches the AST, `ir/tac.h`, or the RISC-V back half.

**In scope (v1):** straight-line analysis with no CFG and no dataflow framework.

1. Constant propagation and folding, including algebraic identities.
2. Constant-condition branch folding.
3. Local control-flow cleanup (unreachable code, unreferenced labels, jump-to-next).
4. Dead pure-instruction elimination by global use counting.
5. Fusion of `t = op a b; x = t` into `x = op a b`.

**Out of scope (v1):** copy propagation, CSE/value numbering, liveness-based DCE, global (cross-block) propagation, loop optimizations, strength reduction, any new opcode.

**Design stance.** The grading criterion is "optimization present: yes/no", so benefit is capped while the cost of a miscompile is unbounded. Every decision below favors conservatism over strength.

## 2. Pipeline Position

```text
AST → sema → lowering → TAC(O0) ──► interpreter gate ──► optimizer ──► TAC(O1) → codegen
                          │                                              │
                          └──────────────── (-O0: skip) ─────────────────┘
```

- `-O0` is the default and the baseline. `-O1` enables the optimizer.
- `-x` / `--execute` never optimizes. The back-half standalone path stays closed so `.tac` tests exercise exactly what they contain.
- The optimizer is a library that links against `ir` only. `codegen` does not link it. Analysis results live in side tables indexed by instruction position; no field is added to `Instruction` or `Operand`.

## 3. Optimizer Contract

### 3.1 Preconditions (input)

- Input is well-formed TAC per `TAC.md` rules 1–7.
- Input has **already passed the interpreter gate** (Section 4): no execution reads an unwritten slot.

### 3.2 Postconditions (output)

1. Output is well-formed TAC per `TAC.md` rules 1–7, re-validated by the reader's validator (Section 8).
2. Only existing opcodes appear: `add`, `mul`, `eq`, `gt`, `ge`, `goto`, `ifFalse`, `ifTrue`, `print`, copy, label. Needing a new opcode (`sub`, `not`, ...) is a change to `TAC.md` and must be agreed with bmngxn first.
3. Observable behavior is identical to the input on every valid execution (Section 5).
4. At fixpoint, no `ifFalse`/`ifTrue` has a literal condition and no binary instruction has two literal operands.
5. Slot names and label names are not renumbered. Passes only delete or rewrite instructions.

### 3.3 Back-half obligation

The back half must accept the whole `TAC.md` grammar, not only the image of lowering. The optimizer enlarges the set of shapes that reach codegen. Section 9 lists them.

## 4. Validity Gate (Order of Operations)

The interpreter traps on reading an unwritten slot. This is the **only** detector for read-before-write: `.bss` is zero, so codegen can never see the bug.

Several transformations remove a read, which can erase the trap:

- `mul x 0`, `eq x x`, `gt x x`, `ge x x` fold to a constant without reading `x`.
- Dead-instruction elimination deletes reads together with the instruction.
- Constant propagation replaces a read of `x` with a literal.

**Rule:** the interpreter runs on O0 TAC first, as the validity gate. The optimizer runs only on programs that passed. Never use interp(O1) as the validity check.

## 5. Observable Behavior

Observable behavior is exactly:

1. The sequence of `print` values.
2. Termination vs. non-termination (the interpreter's instruction limit stands in for non-termination).
3. Exit code `0`.

Consequences:

- A jump is deleted only when its direction is decided at compile time (constant condition) or when it targets the immediately following label.
- A cycle in the CFG is never removed. `L0: goto L0` survives.
- Passes never increase the dynamic instruction count, so a program that finishes under the interpreter's limit at O0 finishes at O1.
- `print` is never deleted, reordered, or duplicated.

## 6. Passes

All arithmetic uses one shared `eval(op, a, b)` function: `add`/`mul` via `uint32_t` then converted back to `int32_t`, comparisons signed. It is the interpreter's function, exposed through a header of its own (not `tac.h`). Trade-off: a bug in `eval` is invisible when comparing interp(O0) with interp(O1), since both share it. QEMU computes with real `add`/`mul`/`slt`, so the O0/O1 comparison under QEMU still catches it (Section 8).

### 6.1 Pass A: Forward scan (propagate, fold, branch-fold)

One linear scan keeps a table `slot → int32 constant`.

**Invalidate rule (the one that must not be forgotten):** clear the entire table at every `<label-def>`. A label is the only point reachable other than by fallthrough, so facts from the preceding code may not hold. This also makes loops safe with no special handling: the loop header is a label.

Per instruction, in order:

1. **Substitute.** For each *operand* (never the destination) naming a slot present in the table, replace it with the literal.
2. **Fold.** Apply the rules below.
3. **Update the table.** *After* steps 1–2: if the result is `dst = literal`, set `table[dst] = literal`; otherwise erase `table[dst]`. Doing this last is what makes self-aliasing (`x.1 = add x.1 1`) correct.

Fold rules (`c`, `c1`, `c2` literals; `x` a slot):

| Pattern | Result |
| :--- | :--- |
| `add c1 c2`, `mul c1 c2`, `eq c1 c2`, `gt c1 c2`, `ge c1 c2` | `dst = eval(...)` |
| `add x 0`, `add 0 x` | `dst = x` |
| `mul x 1`, `mul 1 x` | `dst = x` |
| `mul x 0`, `mul 0 x` | `dst = 0` |
| `eq x x` | `dst = 1` |
| `gt x x` | `dst = 0` |
| `ge x x` | `dst = 1` |
| `ifFalse 0 goto L`, `ifTrue c≠0 goto L` | `goto L` |
| `ifFalse c≠0 goto L`, `ifTrue 0 goto L` | delete instruction |

Notes:

- The "same slot" rules (`eq x x`, ...) compare slot names, never values.
- `gt` and `ge` are not commutative: do not swap operands.
- A fold producing `-2147483648` is legal TAC (`INT` range) and must be printed as that literal.
- The scan never rewrites a conditional into anything but `goto` or nothing.

### 6.2 Pass B: Local control-flow cleanup

1. **Unreachable code.** After an unconditional `goto`, delete every item up to (not including) the next `<label-def>`.
2. **Jump-to-next.** Delete `goto L` when the next item is `L:`.
3. **Unreferenced labels.** Delete `<label-def>` whose label is referenced by no remaining jump. This includes a trailing label (valid to delete: falling off the end is the same as branching to it).

Pass A can make a label unreferenced (it deletes the only branch to it). That makes Pass B delete code, which merges blocks and gives Pass A more to propagate. Hence the iteration in Section 6.5.

### 6.3 Pass C: Dead pure-instruction elimination

Compute `reads[slot]` = number of times the slot appears as an *operand* anywhere in the program. Delete every copy or binary instruction whose destination has `reads == 0`. Recompute and repeat until no deletion occurs (deleting an instruction lowers the counts of its operands).

- `print` and jumps are never deleted by this pass.
- This pass is flow-insensitive and needs no CFG or liveness. It is correct because a slot never read cannot influence anything observable.
- **Known limitation:** a slot read only by its own update (`i.4 = add i.4 1` in a loop whose only reader is itself) counts as read and survives. Removing such dead cycles needs liveness (tier 2).

### 6.4 Pass D: Temp fusion

Pattern, with the two instructions adjacent and no label between them:

```text
t = <rhs>        # copy or binary
x = t
```

Rewrite to `x = <rhs>` when **all** hold:

1. `reads[t] == 1` (the read in `x = t` is the only read in the whole program).
2. `x != t`.

Why this is sound even if `t` has several definitions (hand-written TAC): the only read of `t` is the copy immediately following one particular definition, so it sees exactly that definition. Other definitions of `t` become dead and Pass C removes them.

Self-aliasing in `<rhs>` (`x.1 = add x.1 1`) is allowed by `TAC.md` rule 5.

**Do not** rely on the shape lowering produces. Always count reads on the actual IR.

### 6.5 Driver

```text
repeat (max 16 rounds):
    changed  = A()  ;  changed |= B()  ;  changed |= C()  ;  changed |= D()
until !changed
assert(!changed)   # the cap is a safety net, not a design parameter
```

Termination: every rewrite either deletes an instruction/label or replaces an operation with a copy or literal, so a finite potential decreases. Hitting the cap is a bug.

## 7. Worked Example

Input is the example in `TAC.md`. Hand-computed result (22 instructions → 11, 5 labels → 3). **Verify these numbers by running the tool; do not trust them as-is.**

```text
x.1 = 7
print 10
i.4 = 0
L2:
t4 = gt 2 i.4
ifFalse t4 goto L3
L4:
x.1 = add x.1 1
t6 = eq x.1 8
ifTrue t6 goto L4
i.4 = add i.4 1
goto L2
L3:
print x.1
```

Round 1, Pass A: `t0 = 6`, `t1 = 7`, `x.1 = 7`, `t2 = 1`, `t3 = 1`, `flag.2 = 1`; `ifFalse 1 goto L0` is deleted; `print x.3` becomes `print 10`. The table is cleared at `L0`, `L1`, `L2`, `L4`, so the loop is untouched.
Round 1, Pass B: `L0` is now unreferenced and is deleted; `print 0` is then unreachable after `goto L1` and is deleted; `goto L1` precedes `L1:` and is deleted; `L1` is unreferenced and is deleted.
Round 1, Pass C: `t0..t3`, `flag.2`, `x.3` have no reads and are deleted. `x.1 = 7` stays because the loop reads `x.1`.
Round 1, Pass D: `t5 = add x.1 1; x.1 = t5` and `t7 = add i.4 1; i.4 = t7` are fused.

## 8. Verification

### 8.1 Differential matrix

Extend the S4 comparison to: g++, interp(O0), interp(O1), QEMU(O0), QEMU(O1).

| Mismatch | Owner |
| :--- | :--- |
| interp(O0) ≠ interp(O1) | optimizer |
| interp(O0) = interp(O1) but QEMU(O1) ≠ QEMU(O0) | back half did not handle a valid shape (Section 9), or `eval` bug shared by both interpreters |
| QEMU(O0) ≠ interp(O0) | as before (S4) |

### 8.2 Mechanical checks

- **Validator after every pass** (debug builds): print the TAC, re-read it with the reader, require equality. Reuses the F3 round-trip.
- **Golden tests** per rule in Section 6: small `.tac` input, expected `.tac` output, run in-process (reader → optimizer → printer). These need no QEMU and may use TAC that lowering never emits (several definitions of one temp, hand-written shapes).
- **Idempotence:** optimizing the output again changes nothing.
- **Static and dynamic instruction counts** must not increase.

### 8.3 Bisection

`--opt-bisect-limit=N` stops after the N-th applied rewrite (one counter shared by all passes), so a failing program can be binary-searched to the single rewrite that breaks it. Adding the flag changes the CLI shape and needs bmngxn's agreement.

## 9. Shapes the Back Half Must Handle

These can reach codegen only at `-O1`. Each should exist as a hand-written `.tac` test run through `-x` **before** the optimizer is trusted:

| Shape | Source |
| :--- | :--- |
| Empty program | everything deleted |
| Trailing label with no instruction after it | `L3:` at the end (already valid) |
| Adjacent labels `L0:` / `L1:` | a deleted region between them |
| `print <literal>` | propagation (`print 10`) |
| `dst = <literal>` as the only definition | folding |
| `INT_MIN` literal in a copy and in `print` | `add 2147483647 1` folds to `-2147483648` |
| Wrapped `mul` result literal | `mul 65536 65536` folds to `0` |
| Unconditional `goto` followed directly by a label other than its target | cleanup |

Because of postcondition 4, literal-condition branches (`ifFalse 1 goto L`) and all-literal binary instructions do **not** appear in optimizer output. Those remain valid TAC and should still be tested, but as hardening of the back half rather than as an optimizer requirement.

## 10. Evaluation Plan

Report, per configuration O0, O1, and O1 minus each single pass:

- Static instruction count.
- Dynamic instruction count from the interpreter.

Do not report QEMU wall-clock time: startup dominates and the number is noise. Benefits of the same transformation measured here and in any back-half peephole or register-allocation work must be separated by ablation, otherwise credit cannot be assigned.

## 11. Known Limitations and Trade-offs

| Choice | Alternative | Trade-off |
| :--- | :--- | :--- |
| Table cleared at every label | Dataflow over a CFG | No cross-block facts (the loop body above never sees `x.1 = 7`); needs no CFG, no lattice, no fixpoint over blocks |
| Constant-only propagation | Plus copy propagation | Copy propagation needs invalidation when either side is overwritten, the classic bug source |
| Use-count DCE | Liveness-based DCE | Misses dead cycles; correct without CFG |
| Shared `eval` with the interpreter | Independent implementation | One implementation to maintain; bug invisible to the interp(O0)/interp(O1) comparison, caught only by QEMU |
| Optimization after the gate | Optimize then validate | The gate stays meaningful; costs one extra interpreter run |
| Side tables, no `tac.h` change | Annotate `Instruction` | `tac.h` blast radius stays zero; slightly clunkier analysis code |

## 12. Tier-2 Roadmap (not committed)

CFG construction and forward dataflow for global constant/copy propagation; liveness-based DCE (removes dead cycles); loop rotation using `ifTrue`; boolean-range recovery (`eq t 1` → `t` when every definition of `t` is `0` or `1`). All of these require a CFG module and a dataflow framework with a clean separation between `gen`/`kill` and the worklist.
