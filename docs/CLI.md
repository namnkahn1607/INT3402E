
# Compiler CLI Specification

## 1. Purpose and Pipeline Model

The `int3402e` driver exposes a linear pass-based compiler pipeline. Every valid invocation executes a contiguous slice `[startpoint, endpoint]` of that pipeline, determined by the input kind (startpoint) and the selected mode (endpoint).

```text
source ──► lexer ──[tokens]──► parser ──[ast]──► sema ──[annotated ast]──► lowering ──[tac]──► [opt] ──[tac]──► codegen ──[asm]──► [QEMU]
  0          │         1          │        2       │           -             │          3        │       4          │        5        │      6
             ▼                    ▼                ▼                         ▼                   ▼                  ▼                 ▼
```

- **Passes vs. IRs:** `lexer`, `parser`, `sema`, `lowering`, `opt`, `codegen`, and `QEMU` are passes (`opt` is a collection of TAC→TAC passes). `source`, `tokens`, `ast`, `annotated ast`, `tac`, and `asm` are intermediate representations.
- **Default-disabled passes:** Only `opt` and `QEMU` are disabled by default and require explicit flags (`-O1` and `-x`/`-execute`/`--execute`) to enable. When an IR reaches a disabled pass, it flows unchanged into the next enabled pass.
- **Ordered pipeline boundaries (`0..6`):**

| Boundary | Position | Artifact at Boundary |
| :--- | :--- | :--- |
| `0` | Before `lexer` | C/C++ subset source text |
| `1` | Before `parser` (after `lexer`) | Token stream |
| `2` | Before `sema` (after `parser`) | Pure syntax AST |
| `3` | Before `opt` (after `lowering`) | Unoptimized TAC (`O0`) |
| `4` | Before `codegen` (after `opt`) | Final TAC (`O0` if `opt` skipped, `O1` if `opt` enabled) |
| `5` | After `codegen` | RV32IM assembly (`Standalone` for file output, `Fragment` for stdout) |
| `6` | After `QEMU` | Standalone RV32IM execution via `llvm-mc`, `ld.lld`, `qemu-riscv32`/`qemu-riscv32-static` |

*(Boundary between `sema` and `lowering` is internal: no CLI flag starts or stops there.)*

---

## 2. Input Classification and Startpoints

Input classification establishes the pipeline **startpoint**:

- **Rule 2 (Single input):** At most one positional input path is permitted. Multiple positional paths are rejected with `Usage()` (exit `1`).
- **Option terminator (`--`):** `--` ends option scanning so a single positional filename beginning with `-` is treated as the input path rather than a flag.
- **`.tac` input (`path.ends_with(".tac")`):** Startpoint is boundary **`4` (before `codegen`)**. The file is parsed via `ir::ReadTac`.
  - `.tac` inputs **never** enter `opt`. This keeps standalone `.tac` fixtures strictly unoptimized and preserves the Section 4 interpreter validity gate of `docs/optimization.md`.
  - Under the default endpoint (`5`), `int3402e file.tac` emits an RV32IM assembly fragment to stdout (fixing the pre-CLI-spec gap where `.tac` was only recognized under `-x`).
- **Source input (any other path, or omitted path reading stdin):** Startpoint is boundary **`0` (before `lexer`)**. Any non-`.tac` path (`.cpp`, `.c`, extensionless, etc.) or stdin is treated as C/C++ subset source.
- **Stdin restriction:** `-x` / `-execute` / `--execute` requires an explicit file path; invoking it without a path is rejected with `Usage()`. All other endpoints read C/C++ subset source from stdin when no path is given.

---

## 3. Flag Groups

All CLI flags belong to one of two orthogonal groups. Flags from different groups may appear in any order before `--` (and before or after the positional input path). Any unrecognized `-*` argument before `--` fails with `Usage()`.

### Group 1: Optimization Level (`opt` pass, boundaries `3..4`)

| Flag | Effect | Default |
| :--- | :--- | :--- |
| `-O0` | Disables `opt` (passes `TAC(O0)` unchanged to `codegen`/`--dump-tac`). | Yes (when omitted) |
| `-O1` | Enables `opt` (runs TAC→TAC optimization passes). | No |

### Group 2: Pipeline Endpoint

| Flag | Endpoint Boundary | Output / Behavior |
| :--- | :--- | :--- |
| `--dump-token` | `1` (before `parser`) | Prints lexed token stream (`token = <id>, lexeme = "<text>"`) to stdout. |
| `--dump-ast` | `2` (before `sema`) | Prints pure syntax AST (`ast::DumpAst`) to stdout. Does not run `sema`, allowing AST inspection on semantically invalid code. |
| `--dump-tac` | `4` (before `codegen`) | Prints textual TAC (`ir::PrintTac`, after `opt` if `-O1` is active) to stdout. Replaces `--dump-ir`. |
| `-S` | `5` (after `codegen`) | Prints an RV32IM assembly fragment to stdout. The fragment includes program code and storage slots and omits the entry point, exit sequence and runtime definitions. |
| *(omitted)* | `5` (after `codegen`) | Compiles a `.cpp` path to files beside the source. For stdin, `.tac` and other source paths, prints the assembly fragment to stdout. |
| `-x`, `-execute`, `--execute` | `6` (after `QEMU`) | Emits `AssemblyFormat::Standalone`, assembles/links into a temporary directory, runs under QEMU, forwards guest stdout, and exits with the guest status. |

No other CLI flags exist. Internal optimizer controls (`bisect_limit`, per-pass ablation toggles) live in `opt::OptimizeOptions` rather than CLI flags.

---

## 4. Composition Rules

An invocation is valid if and only if it satisfies all three rules:

1. **Rule 1 (Group exclusivity):** At most one flag from Group 1 (`-O0`, `-O1`) and at most one flag from Group 2 (`-S`, `--dump-token`, `--dump-ast`, `--dump-tac`, `-x`/`-execute`/`--execute`) may appear. Duplicate flags in the same group (e.g., `-O0 -O1`, `-O1 -O1`, `--dump-token --dump-ast`, `--dump-tac -x`, `-x --execute`) fail with `Usage()` (exit `1`).
2. **Rule 2 (Single input):** At most one positional input file is given, and `-x`/`-execute`/`--execute` has an explicit file path (no stdin).
3. **Rule 3 (Pipeline reachability):**
   - **Forward non-empty slice:** `startpoint < endpoint`. At least one pass must execute (rejects `file.tac --dump-token`, `file.tac --dump-ast`, and `file.tac --dump-tac`).
   - **Pass-toggle reachability:** Any explicitly passed Group 1 flag (`-O0` or `-O1`) requires the `opt` pass to lie inside `[startpoint, endpoint]`, i.e. `startpoint <= 3` and `endpoint >= 4`. Omitting `-O*` is valid for any slice; explicitly passing `-O0` or `-O1` when `opt` is not reached (e.g., `--dump-token -O0`, `--dump-ast -O1`, `-O0 file.tac`, `-x -O1 file.tac`) fails with `Usage()` (exit `1`), so flags are never silently ignored.

---

## 5. Validity Matrix and Examples

### Endpoint × Input Matrix

| Endpoint Flag | Source / stdin (`startpoint = 0`) | `.tac` file (`startpoint = 4`) |
| :--- | :--- | :--- |
| `--dump-token` | Valid (`-O*` rejected by Rule 3) | Rejected by Rule 3 (`4 < 1` false) |
| `--dump-ast` | Valid (`-O*` rejected by Rule 3) | Rejected by Rule 3 (`4 < 2` false) |
| `--dump-tac` | Valid with omitted, `-O0`, or `-O1` | Rejected by Rule 3 (`4 < 4` false) |
| *(default)* / `-S` | Valid with omitted, `-O0`, or `-O1` | Valid (`-O*` rejected by Rule 3; no stdin `.tac`) |
| `-x` / `-execute` / `--execute` | Valid with file path + omitted, `-O0`, or `-O1` | Valid with omitted (`-O*` rejected by Rule 3) |

### Examples

Valid invocations:

```sh
int3402e foo.cpp                     # source -> foo.tac, foo.s, foo.log (O0)
int3402e -O1 foo.cpp                 # source -> opt(O1) -> foo.tac, foo.s, foo.log
int3402e -S -O1 foo.cpp              # source -> opt(O1) -> RV32IM asm fragment on stdout
int3402e --dump-tac -O1 foo.cpp      # source -> opt(O1) -> TAC on stdout
int3402e -O1 -x foo.cpp              # source -> opt(O1) -> QEMU execution
int3402e --dump-ast < foo.cpp        # stdin -> syntax AST on stdout
int3402e foo.tac                     # .tac -> RV32IM asm fragment
int3402e -x -- -weird.tac            # .tac starting with '-' -> QEMU execution
```

Rejected invocations (`Usage()`, exit `1`):

```sh
int3402e -O0 -O1 foo.cpp             # Rule 1: two Group 1 flags
int3402e --dump-token --dump-ast     # Rule 1: two Group 2 flags
int3402e -x --execute foo.cpp        # Rule 1: two Group 2 flags
int3402e a.cpp b.cpp                 # Rule 2: multiple inputs
int3402e -x                          # Rule 2: -x requires a file path
int3402e --dump-tac foo.tac          # Rule 3: startpoint (4) not < endpoint (4)
int3402e --dump-ast foo.tac          # Rule 3: startpoint (4) not < endpoint (2)
int3402e --dump-token -O0 foo.cpp    # Rule 3: opt (3..4) outside slice (0..1)
int3402e --dump-ast -O1 foo.cpp      # Rule 3: opt (3..4) outside slice (0..2)
int3402e -O0 foo.tac                 # Rule 3: opt (3..4) outside slice (4..5)
int3402e -x -O1 foo.tac              # Rule 3: opt (3..4) outside slice (4..6)
```

---

## 6. Usage, Diagnostics, and Exit Codes

- **Usage string (stderr, exit `1`):**
  ```text
  Usage: int3402e [-O0|-O1] [-S|--dump-token|--dump-ast|--dump-tac] [--] [source-file|file.tac]
         int3402e [-O0|-O1] (-x|-execute|--execute) [--] source-file|file.tac
  ```
- **Stream separation:** Stdout receives only the requested pipeline output (tokens, AST, TAC, RV32IM assembly fragment, or guest stdout under `-x`). File compilation leaves stdout empty. Usage text and all compiler/toolchain diagnostics go to stderr.
- **Stage halting:** Only `main()` decides whether to halt compilation. Parser errors halt before `sema` (avoiding undeclared-identifier cascades); `sema` errors halt before `lowering`.
- **Exit codes:**
  - `0` on success for all non-`-x` endpoints.
  - `1` on usage error, source read failure, lex/parse/sema/TAC-read error, output flush failure, or `-x` toolchain failure (`llvm-mc`, `ld.lld`, or failure to spawn QEMU).
  - Guest exit status (or `128 + signal`) on `-x` execution.

---

## 7. Default Compilation Files

For a `.cpp` input with no endpoint flag, the driver replaces the source
extension to derive these paths in the source directory.

| Extension | Contents |
| :--- | :--- |
| `.tac` | Final TAC, after TAC optimization if `-O1` is active |
| `.s` | Standalone RV32IM assembly |
| `.log` | UTF-8 JSON report, attempted on every file compilation |

The compiler replaces each output after it has been written successfully.
A failing compilation leaves any existing artifacts for stages that it did
not complete in place. Use the exit status and log to check the current attempt.
Assembly, linking and QEMU execution happen under `-x` with temporary files.

The log has five fields.

- `source` is the source filename, including its extension.
- `status` is `success` or `failed`.
- `errors` contains objects with `code`, `line` and `message`. The driver uses
  `LEX` for lexer errors, `SYN` for parse errors, `SEM` for semantic errors,
  `TAC` for TAC output errors, `CDG` for RISC-V output errors and `OTH` for
  source I/O errors. A missing source location is represented by `null`.
- `symbols` contains objects with `id`, `name`, `type`, `scope` and `line`.
  IDs match the names used in TAC, such as `x.1`. The file scope is `S0`.
  Declarations collected during a failed Sema pass are included.
- `tac` contains quadruples `[op, arg1, arg2, result]` such as
  `["ASSIGN", 2, null, "x.1"]`. Branch targets and label definitions use the
  `result` position.

An unavailable symbol table or TAC is `null`. An available empty collection
is `[]`.

## 8. Key Design Trade-offs

| Choice | Alternative | Trade-off |
| :--- | :--- | :--- |
| `.tac` startpoint before `codegen` (`4`) | Startpoint before `opt` (`3`) | Preserves the Section 4 validity gate and prevents accidental optimization of `.tac` fixtures; standalone `.tac` optimization uses the `opt` library/test harness rather than CLI. |
| `--dump-ast` before `sema` (`2`) | After `sema` | Allows inspecting the AST on semantically invalid programs; matches syntax-only `ast::DumpAst`. |
| Reject explicit `-O0` outside `[startpoint, endpoint]` | Silently ignore `-O0` when `opt` does not run | Uniform Rule 3 enforcement; avoids silently ignoring flags, at the cost of rejecting `--dump-ast -O0`. |
| `-x` as a Group 2 endpoint | Separate QEMU toggle flag | Collapses CLI flags to two orthogonal groups and reflects that `-x` alters `codegen` output (`Standalone` vs. `Fragment`). |
| Rename `--dump-ir` to `--dump-tac` | Keep `--dump-ir` | Distinguishes TAC from token/AST IRs; breaks existing callers/tests until updated. |
