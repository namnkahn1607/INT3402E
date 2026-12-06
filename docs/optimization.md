# TAC Optimization Specification (Tier 1: Intra-Basic-Block)

## 1. Purpose and Scope

This document specifies the optional middle-end optimizer that transforms TAC into smaller, equivalent TAC. It is a **TAC → TAC** pass pipeline defined entirely against `docs/TAC.md`; it never touches the AST, `ir/tac.h`, or the RISC-V back half.

**In scope (v1):** straight-line analysis with no CFG and no dataflow framework.

1. Constant propagation and folding, including algebraic identities and removal of self-copies (`x = x`).
2. Constant-condition branch folding.
3. Local control-flow cleanup (unreachable code, unreferenced labels, jump-to-next).
4. Dead pure-instruction elimination by global use counting.
5. Fusion of `t = op a b; x = t` into `x = op a b`.

**Out of scope (v1):** copy propagation, CSE/value numbering, liveness-based DCE, global (cross-block) propagation, loop optimizations, strength reduction, any new opcode.

**Design stance.** The grading criterion is "optimization present: yes/no", so benefit is capped while the cost of a miscompile is unbounded. Every decision below favors conservatism over strength.

## 2. Pipeline Position

```text
AST → sema → lowering → TAC(O0) ──────► optimizer ──────► TAC(O1) → codegen
                          │                                   ▲
                          └─────────── (-O0: skip) ───────────┘
```

The interpreter gate (Section 4) is **not** a compiler stage. It lives in the test harness and is an API precondition of `optimize()`.

CLI semantics (full specification in `docs/CLI.md`):

- `-O0` is the default and the baseline. `-O1` enables the optimizer. Both apply only to pipelines that reach `opt` on source inputs (`--dump-tac`, default RV32IM assembly fragment, and `-x`/`-execute`/`--execute` on source files).
- `-O0` / `-O1` combined with `.tac` inputs (including `-x` on `.tac`), `--dump-ast`, or `--dump-token` is rejected with `Usage()` (exit 1). Silently ignoring the flag would hide a wrong assumption about what ran.
- Two `-O` flags in one command line (including `-O0 -O1`) are rejected with `Usage()`, consistent with the existing mode flags.
- `.tac` inputs enter directly before `codegen` and never optimize (`-x` on `.tac` keeps standalone back-half tests exercising exactly what they contain).
- No other CLI flag is added. Debug and ablation controls live in the C++ struct `opt::OptimizeOptions` (bisect limit, per-pass enable toggles), so the CLI shape shared with the back half does not change.
- The optimizer is a library that links against `ir` only. `codegen` does not link it. Analysis results live in side tables indexed by instruction position; no field is added to `Instruction` or `Operand`.

## 3. Optimizer Contract

### 3.1 Preconditions (input)

- Input is well-formed TAC per `TAC.md` rules 1–7.
- No execution reads an unwritten slot (Section 4). For TAC lowered from source this holds by construction (`TAC.md` rule 6: lowering emits `x = 0` for every uninitialized declaration). For hand-written `.tac`, the caller must establish it.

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

**Rule:** the interpreter runs on O0 TAC first, as the validity gate, and the optimizer runs only on programs that passed. Never use interp(O1) as the validity check.

**Placement.** The gate belongs to the test and verification harness (S3/S4), and is a documented precondition of the `optimize()` API for standalone TAC callers. It must **not** run inside the compiler driver (`-O1`, `--dump-tac -O1`, `-x -O1` on source):

- It would execute the user's program at compile time, conflating compile time with run time.
- A valid program with an infinite loop (`do {} while (true);`) or more than the step limit would fail to compile at `-O1`.
- For compiler-lowered TAC, rule 6 already holds by construction, so the gate there only catches lowering bugs.

Trade-off: at `-O1` the compiler itself does not catch a lowering bug that reads an unwritten slot. That protection comes only from every corpus program passing the interpreter first.

## 5. Observable Behavior

Observable behavior is exactly:

1. The sequence of `print` values.
2. Termination vs. non-termination (the interpreter's instruction limit stands in for non-termination).
3. Exit code `0`.

Consequences:

- A jump is deleted only when its direction is decided at compile time (constant condition) or when it targets the immediately following label.
- A cycle in the CFG is never removed. `L0: goto L0` survives.
- Passes never increase the dynamic count of executed items (whether or not labels are counted), so a program that finishes under the interpreter's step limit at O0 finishes at O1.
- `print` is never deleted, reordered, or duplicated.

## 6. Passes

All arithmetic uses one shared `eval(op, a, b)` function: `add`/`mul` via `uint32_t` then converted back to `int32_t`, comparisons signed. It is the interpreter's function, exposed through a header of its own (not `tac.h`). Trade-off: a bug in `eval` is invisible when comparing interp(O0) with interp(O1), since both share it. QEMU computes with real `add`/`mul`/`slt`, so the O0/O1 comparison under QEMU still catches it (Section 8).

**Place identity.** A *Place* is a `VAR` or a `TEMP`, identified by its **full token**: `(name, id)` for a `VAR`, `t<n>` for a `TEMP`. Standalone TAC may contain distinct variables with the same numeric id (`a.0` and `a0.0`), so keying any side table by id alone merges distinct slots and miscompiles silently. All tables below (`slot → constant`, `reads[slot]`) key on the full token. `ir/tac.h` is untouched.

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
| `x = x` (copy of a slot to itself, after substitution) | delete instruction |
| `ifFalse 0 goto L`, `ifTrue c≠0 goto L` | `goto L` |
| `ifFalse c≠0 goto L`, `ifTrue 0 goto L` | delete instruction |

Notes:

- The "same slot" rules (`eq x x`, ...) compare slot names, never values.
- Self-copies arise from legal source such as `x = x + 0;` (`add x 0` folds to `x = x`). If `x` is a known constant, substitution already turned the instruction into `x = c`, so the deletion rule only sees slots of unknown value. Deleting the instruction leaves the table unchanged, which is correct because `x` is unchanged. It also lowers `reads[x]`, which lets Pass C act. Like `mul x 0`, it removes a read, so the Section 4 gate applies.
- `gt` and `ge` are not commutative: do not swap operands.
- A fold producing `-2147483648` is legal TAC (`INT` range) and must be printed as that literal.
- The scan never rewrites a conditional into anything but `goto` or nothing.

### 6.2 Pass B: Local control-flow cleanup

1. **Unreachable code.** After an unconditional `goto`, delete every item up to (not including) the next `<label-def>`.
2. **Jump-to-next.** Delete `goto L` when the next item is `L:`.
3. **Unreferenced labels.** Delete a `<label-def>` that no remaining jump references. A trailing label is deleted only under this same condition: an unreferenced trailing label is sound to delete because falling off the end and reaching it coincide. A **referenced** trailing label (`L3:` in Section 7) must stay (`TAC.md` rule 2).

**Sub-step order.** Pass B runs 3 → 1 → 2 → 3 and repeats until none of them changes anything (a local fixpoint). Removing an unreferenced label can expose unreachable code, and deleting code can remove the last reference to another label, so a single pass over the three sub-steps is not enough.

Pass A can make a label unreferenced (it deletes the only branch to it). That makes Pass B delete code, which merges blocks and gives Pass A more to propagate. Hence the outer iteration in Section 6.5. Making Pass B reach its own fixpoint reduces the number of outer rounds but does not remove the need for the size-proportional bound there, because Pass A depends on Pass B's result across round boundaries.

### 6.3 Pass C: Dead pure-instruction elimination

Compute `reads[slot]` = number of times the slot appears as an *operand* anywhere in the program. Delete every copy or binary instruction whose destination has `reads == 0`. Recompute and repeat until no deletion occurs (deleting an instruction lowers the counts of its operands).

- `print` and jumps are never deleted by this pass.
- This pass is flow-insensitive and needs no CFG or liveness. It is correct because a slot never read cannot influence anything observable.
- **Known limitation:** a slot read only by its own update (`i.4 = add i.4 1` in a loop whose only reader is itself) counts as read and survives. Removing such dead cycles needs liveness (tier 2). Self-copy deletion (Section 6.1) handles only the degenerate one-instruction cycle `x = x`, not longer ones.

### 6.4 Pass D: Copy fusion

`t` and `x` may each be a `VAR` or a `TEMP`. Soundness rests on the read count and adjacency, not on the kind of slot, so a single-use user variable (`int tmp = a + b; x = tmp;`) is fused as well. Trade-off: the user-declared name disappears from `--dump-tac -O1`; since names are already alpha-renamed to `<name>.<id>`, little readability is lost.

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
bound = 4 * initial_items + 1          # items = instructions + labels, counted once at entry
for (round = 1; ; ++round):
    assert(round <= bound)             # skipped when stopped early by bisect_limit
    changed  = A()
    changed |= B()
    changed |= C()
    changed |= D()
    if (!changed) break
```

**Why a fixed cap is wrong.** Pass A clears its table at every label, and a label stays until Pass B deletes it at the end of a round. A chain of N dependent ifs (`if (x == 0) { x = 1; } if (x == 1) { x = 2; } ...`) therefore peels one `if` per round and needs about N rounds. A cap of 16 either aborts on valid input (with the assert) or leaves literal-condition branches behind (without it), violating postcondition 4 and idempotence.

**Termination and bound.** Define three counts over the program:

- `I` = number of items (instructions + labels).
- `B` = number of binary instructions + conditional jumps.
- `N` = number of non-literal operand occurrences.

Let `Φ = I + B + N`. Every rewrite in Passes A to D leaves each of `I`, `B`, `N` unchanged or smaller, and strictly lowers at least one:

| Rewrite | Effect |
| :--- | :--- |
| Substitute slot by literal | `N` −1 |
| Fold binary with literal operands | `B` −1 |
| Algebraic identity (`add x 0`, `mul x 0`, `eq x x`, ...) | `B` −1; `N` unchanged or smaller |
| Conditional jump to `goto`, or deleted | `B` −1 (and `I` −1 if deleted) |
| Self-copy deletion, Pass B/C deletions | `I` −1 (`N`, `B` may also drop) |
| Copy fusion | `I` −1, `N` −1 |

Hence `Φ` strictly decreases with every rewrite. An initial item contributes at most 4 (one binary instruction: 1 + 1 + 2 operands), so `Φ ≤ 4 * initial_items` at entry, at most that many rounds change anything, and one more round finds no change. This justifies `bound`. In practice the bound is loose; it exists so the assert has a proof behind it, not as a performance target.

Cost: worst case on a sequential `if` chain is O(N²) rather than O(N). Accepted: correctness first, compiler speed second.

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
Round 1, Pass B (sub-step order 3 → 1 → 2 → 3): `L0` is now unreferenced and is deleted; `print 0` is then unreachable after `goto L1` and is deleted; `goto L1` precedes `L1:` and is deleted; `L1` is then unreferenced and is deleted. `L2`, `L3`, `L4` stay because jumps still reference them, including the trailing `L3:`.
Round 1, Pass C: `t0..t3`, `flag.2`, `x.3` have no reads and are deleted. `x.1 = 7` stays because the loop reads `x.1`.
Round 1, Pass D (copy fusion): `t5 = add x.1 1; x.1 = t5` and `t7 = add i.4 1; i.4 = t7` are fused.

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
- **Sequential `if` chains** of length 20 and 200 (`if (x == 0) { x = 1; } if (x == 1) { x = 2; } ...`): they must reach fixpoint without tripping the round bound of Section 6.5. If the bound is wrong, this test catches it.
- **Self-copy:** `x.1 = add x.1 0` inside a loop reduces to nothing and lets Pass C delete otherwise dead definitions of `x.1`.
- **Place identity:** a program using both `a.0` and `a0.0` is optimized without merging them.
- **Static and dynamic instruction counts** must not increase.

### 8.3 Bisection

`opt::OptimizeOptions::bisect_limit = N` stops after the N-th applied rewrite (one counter shared by all passes), so a failing program can be binary-searched to the single rewrite that breaks it. When it stops the run early, the round-bound assert of Section 6.5 is skipped. The same struct carries per-pass enable toggles for the Section 10 ablation.

No CLI flag exposes these, so the CLI shared with the back half stays `-O0` / `-O1` only. A small driver under `tests/` calls the API with a limit. Avoid environment variables: they are hidden global state.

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

**Fixtures required before trusting `-O1` under QEMU.** Reading the codegen is not a substitute for running it. Standalone `-x` fixtures must exist for: adjacent labels (`L0:` then `L1:`), `goto` directly before a different label, and an `INT_MIN` copy followed by `print`. Add the remaining shapes in the table as they are found missing.

Because of postcondition 4, literal-condition branches (`ifFalse 1 goto L`) and all-literal binary instructions do **not** appear in optimizer output. Those remain valid TAC and should still be tested, but as hardening of the back half rather than as an optimizer requirement.

## 10. Evaluation Plan

Report, per configuration O0, O1, and O1 minus each single pass:

- Static instruction count, **excluding labels** (labels have zero RV32IM runtime cost).
- Dynamic instruction count from the interpreter, also excluding labels. `InterpretTac`'s `steps_executed` counts `LabelInst` dispatches, so subtract label dispatches (or count them separately) before reporting; otherwise deleting an unreferenced label looks like a speedup it is not.
- Labels removed, reported as its own line.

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
| Round bound proportional to program size, with proof | Fixed cap (16) | Worst case O(N²) on sequential `if` chains; the assert is justified and valid input never aborts |
| Gate in the harness, precondition of `optimize()` | Gate inside the compiler driver | Compiler does not execute user programs; at `-O1` it cannot itself catch a lowering bug that reads an unwritten slot |
| Copy fusion on any Place | Temps only | Simpler and fuses single-use user variables; the user name disappears from `--dump-tac -O1` |
| Reject `-O` on `.tac` / `--dump-ast` / `--dump-token` and duplicate `-O` | Ignore or last-flag-wins | Stricter CLI; no silently ignored flag |

## 12. Tier-2 Roadmap (not committed)

CFG construction and forward dataflow for global constant/copy propagation; liveness-based DCE (removes dead cycles); loop rotation using `ifTrue`; boolean-range recovery (`eq t 1` → `t` when every definition of `t` is `0` or `1`). All of these require a CFG module and a dataflow framework with a clean separation between `gen`/`kill` and the worklist.
