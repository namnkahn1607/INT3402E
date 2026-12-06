# C++ to RISC-V compiler

## Quick start

Development environments: Arch Linux and Ubuntu 24.04. The automated CI
baseline is Ubuntu 24.04, GCC and Clang, Debug and Release.

Requirements: CMake >= 3.28, Ninja, a C++20 compiler, Flex >= 2.6, and Git.

On Arch Linux (updates the system as well as installing build tools):

```sh
sudo pacman -Syu --needed base-devel clang cmake ninja flex git
```

On Ubuntu 24.04:

```sh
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
```

The CLI accepts either a source file or I/O redirection (pipe):

```sh
printf 'int answer = 42;\n' | ./build/debug/src/int3402e
./build/debug/src/int3402e <source-file.cpp>
```

It prints diagnostic messages to stderr.

`--dump-ir` writes TAC for MiniC++ source to stdout. `-S` takes the same
source and writes RV32IM assembly to stdout. To keep both intermediate forms
and run the result, use the following commands from the repository root.

```sh
./build/debug/src/int3402e --dump-ir tests/corpus/documented.cpp > /tmp/documented.tac
./build/debug/src/int3402e -S tests/corpus/documented.cpp > /tmp/documented.s
llvm-mc -triple=riscv32-unknown-linux-gnu -mattr=+m -filetype=obj /tmp/documented.s -o /tmp/documented.o
ld.lld -m elf32lriscv /tmp/documented.o -o /tmp/documented-rv32
qemu-riscv32 /tmp/documented-rv32
```

This example prints two lines containing `10` and exits with status `0`.
If your QEMU binary is named `qemu-riscv32-static`, use that name instead.

Use `-x` or `--execute` to assemble and run a standalone TAC file. This mode
looks for `llvm-mc`, `ld.lld`, and `qemu-riscv32` (or `qemu-riscv32-static`) in
`PATH` and returns the guest's exit code.

```sh
./build/debug/src/int3402e -x tests/codegen/tac/documented.tac
```

## Current focus

For the supported context-free grammar (CFG), see [docs/CFG.md](docs/CFG.md).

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
See the [syntax-analysis specification](openspec/specs/syntax-analysis/spec.md)
for the authoritative grammar and remaining restrictions.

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
The same suite compiles each source corpus fixture with `-S`, assembles and
links the result, then compares QEMU output and exit status with its `.expected`.

## MiniC++ source corpus

The [source corpus](tests/corpus) pairs MiniC++ `.cpp` files with JSON
`.expected` files containing `stdout` and `exit_code`. The g++ oracle wraps
each fixture in `main`, supplies `print` overloads for `int` and `bool`, and
compiles with `-fwrapv` to match TAC's signed arithmetic. Corpus cases use
defined C++ behavior and avoid implicit conversions between `int` and `bool`,
unparenthesized comparison chains, and decimal literals with leading zeroes.

Run the oracle checks with `ctest --preset debug -L oracle` after configuring
with Python 3 and `g++` available.

## Layout

Module                 | Pipeline
---------------------- | ----------------------------------------
[ast](src/ast)         | AST node types
[lexer](src/lexer)     | Source text -> token stream
[parser](src/parser)   | Token stream -> AST
[sema](src/sema)       | Semantic analysis / AST type checking
[ir](src/ir)           | Intermediate representation
[codegen](src/codegen) | IR -> RISC-V assembly
[common](src/common)   | Shared utility: diagnostic, reporting...

## CI

GitHub Actions runs on pushes, pull requests, and manual dispatch. It builds and
tests GCC/Clang x Debug/Release with handwritten-code warnings treated as errors,
and checks a build with testing disabled.
