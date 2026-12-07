# C/C++ subset to RISC-V compiler

## Quick start

**Development environments:** Arch Linux and Ubuntu 24.04. The automated CI
baseline is Ubuntu 24.04, GCC and Clang, Debug and Release.

**Requirements:** CMake >= 3.28, Ninja, a C++20 compiler, Flex >= 2.6, and Git.

```sh
# On Arch Linux
sudo pacman -Syu --needed base-devel clang cmake ninja flex git

# On Ubuntu
sudo apt-get update
sudo apt-get install -y build-essential clang cmake ninja-build flex git
```

Both distributions use the same commands below. Ubuntu installations must meet
the CMake >= 3.28 requirement; the package instructions target Ubuntu 24.04.

From the repository root:

```sh
cmake --preset debug
cmake --build --preset debug --parallel
ctest --preset debug
cmake --install build/debug --prefix ~/.local
```

Ensure `~/.local/bin` is on your `PATH` (or invoke `./build/debug/bin/int3402e` directly without installing, e.g. during active development; `release` works identically with `build/release`).

Pass a `.cpp` file to compile it. The compiler writes three files beside the
source, using the same base name.

- `.tac` contains the final three-address code.
- `.s` contains standalone RV32IM assembly, including the Linux entry point
  and any required runtime code.
- `.log` contains the compilation status, errors, available symbol table and
  TAC quadruples as UTF-8 JSON. The compiler also writes it on failure when
  the output directory allows it.

Use `-S` to print an assembly fragment for inspection. Passing a `.tac` file
or reading source from stdin also prints the fragment by default.

```sh
source_file=tests/corpus/documented/documented.cpp
int3402e "$source_file"
python3 -m json.tool tests/corpus/documented/documented.log
int3402e -S -O1 "$source_file"
int3402e tests/codegen/tac/documented.tac
int3402e -x "$source_file"
int3402e -O1 -x "$source_file"
```

`-O1` enables TAC optimization. Omitting the flag uses `-O0`. An explicit
`-O0` or `-O1` is accepted only for source input with `--dump-tac`, compilation,
assembly inspection or execution. A `.tac` input goes directly to codegen and
supports assembly output and execution.

`-x` and `-execute` (also spelled `--execute`) build and run the full executable
on QEMU and return the guest's exit code. Execution requires an explicit source
or `.tac` path and uses `llvm-mc`, `ld.lld` and `qemu-riscv32` (or
`qemu-riscv32-static`) in `PATH`. The documented example prints two lines
containing `10` and exits with status `0`.

```sh
int3402e -execute tests/codegen/tac/documented.tac
```

The inspection modes print the token stream, syntax AST or textual TAC
respectively. Assembly and inspection modes read source in C++ from stdin if
the path is omitted. Diagnostics go to stderr. Use at most one output mode and
one optimization flag per invocation. Put `--` before a filename that begins
with a dash. See [docs/CLI.md](docs/CLI.md) for the full CLI specification.

```sh
source_file=tests/corpus/documented/documented.cpp
int3402e --dump-token "$source_file"
int3402e --dump-ast "$source_file"
int3402e --dump-tac "$source_file"
int3402e --dump-tac -O1 "$source_file"
printf 'print(42);\n' | int3402e
```

## Current focus

For the supported context-free grammar (CFG), see [CFG.md](docs/CFG.md).

The parser library accepts declarations and statements directly, without a
function or outer-block wrapper:

```cpp
int x = 1;
bool ready = true;
if (ready) { print(x); }
x = x + 1;
```

Function declarations and definitions, including `int main()`, are deferred.
`main` is an ordinary identifier; `print` remains a keyword and built-in statement.
Empty source files are valid. The owning `ast::TranslationUnit::statements` list
preserves source order, with variable declarations wrapped in `DeclStmt`.

## Build details

Presets must be selected explicitly. Use `release` for an optimized build.
CMake chooses the system compiler by default. To choose another compiler,
specify `CXX=<compiler> cmake --preset <preset>` on the first configure of a
fresh build directory.

Tests download GoogleTest **v1.18.0** on first configure. Builds reuse the
downloaded source.

Build without GoogleTest:

```sh
cmake -S . -B build/no-tests -G Ninja -DBUILD_TESTING=OFF -DCMAKE_BUILD_TYPE=Release
cmake --build build/no-tests --parallel
```

## RV32IM execution tests

CTest enables the `qemu` suite when Python 3, `llvm-mc`, `ld.lld`, and
`qemu-riscv32` (or `qemu-riscv32-static`) are available at configure time.
Reconfigure and build after making the tools available, then run the suite with
`ctest --preset debug -L qemu`.

Each `.tac` fixture in [tests/codegen/tac](tests/codegen/tac) has a JSON
`.expected` file with `stdout` and `exit_code` fields. The harness runs fixtures
through the CLI, compares stdout byte for byte and treats a `null` exit code as
an expected five-second timeout.
The same suite runs each source corpus fixture through `-x` and compares
QEMU output and exit status with its `.expected`.

## Source corpus

Each fixture in the [source corpus](tests/corpus) has its own directory with
a `.cpp` source file and a JSON `.expected` file containing `stdout` and
`exit_code`. Running the compiler on the source file puts the generated
`.tac`, `.s` and `.log` files in that fixture directory. The g++ oracle wraps
each fixture in `main`, supplies `print` overloads for `int` and `bool`, and
compiles with `-fwrapv` to match TAC's signed arithmetic. Corpus cases use
defined C/C++ behavior and avoid implicit conversions between `int` and `bool`,
unparenthesized comparison chains, and decimal literals with leading zeroes.

Run the oracle checks with `ctest --preset debug -L oracle` after configuring
with Python 3 and `g++` available.

## Layout

| Module                 | Pipeline                                 |
| ---------------------- | ---------------------------------------- |
| [ast](src/ast)         | AST node types                           |
| [lexer](src/lexer)     | Source text -> token stream              |
| [parser](src/parser)   | Token stream -> AST                      |
| [sema](src/sema)       | Semantic analysis / AST type checking    |
| [ir](src/ir)           | Intermediate representation              |
| [opt](src/opt)         | TAC → TAC optimization passes            |
| [codegen](src/codegen) | IR -> RISC-V assembly                    |
| [common](src/common)   | Shared utility: diagnostic, reporting... |

## CI

GitHub Actions runs on pushes, pull requests, and manual dispatch. It builds and
tests GCC/Clang x Debug/Release with handwritten-code warnings treated as errors,
and checks a build with testing disabled.
