import os
import subprocess
import sys
import tempfile
from pathlib import Path


def check(result, status, stdout=b"", diagnostic=None):
    stderr_ok = (
        result.stderr == b"" if diagnostic is None else diagnostic in result.stderr
    )
    if (result.returncode, result.stdout) != (status, stdout) or not stderr_ok:
        raise AssertionError(
            f"{result.args!r} returned {result.returncode}\n"
            f"stdout: {result.stdout!r}\nstderr: {result.stderr!r}"
        )


def write_tool(path, script):
    path.write_text("#!/bin/sh\n" + script + "\n", encoding="ascii")
    path.chmod(0o700)


def main(compiler):
    with tempfile.TemporaryDirectory(prefix="int3402e CLI ") as temporary:
        directory = Path(temporary)
        tools = directory / "tools"
        tools.mkdir()
        environment = {**os.environ, "PATH": str(tools), "TMPDIR": str(directory)}

        def run(*args, stdin=b""):
            return subprocess.run(
                [compiler, *args],
                cwd=directory,
                check=False,
                env=environment,
                input=stdin,
                capture_output=True,
                timeout=5,
            )

        source_program = b"int x = 6;\nprint(x * 7);\n"
        cpp = "-fixture with spaces.cpp"
        (directory / cpp).write_bytes(source_program)
        emitted = run("-S", "--", cpp)
        for fragment in (
            b"    .text\n",
            b"    mul ",
            b"call __print_int\n",
            b".Lslot_var_x.1:\n",
        ):
            if fragment not in emitted.stdout:
                raise AssertionError(f"missing {fragment!r} in generated assembly")
        for wrapper in (
            b"_start",
            b"__print_int:\n",
            b"ecall",
            b".note.GNU-stack",
            b".option norelax",
        ):
            if wrapper in emitted.stdout:
                raise AssertionError(f"unexpected {wrapper!r} in assembly fragment")
        check(emitted, 0, stdout=emitted.stdout)
        check(run("-O0", "-S", "--", cpp), 0, stdout=emitted.stdout)
        check(run(stdin=source_program), 0, stdout=emitted.stdout)

        optimized = run("-O1", "-S", "--", cpp)
        check(optimized, 0, stdout=optimized.stdout)
        for fragment in (b"    .text\n", b"    li a0, 42\n", b"call __print_int\n"):
            if fragment not in optimized.stdout:
                raise AssertionError(
                    f"missing {fragment!r} in -O1 assembly: {optimized.stdout!r}"
                )
        for unoptimized in (b"    mul ", b".Lslot_var_x.1:"):
            if unoptimized in optimized.stdout:
                raise AssertionError(
                    f"unexpected {unoptimized!r} in -O1 assembly: {optimized.stdout!r}"
                )

        check(run("-S", "-x", "--", cpp), 1, diagnostic=b"Usage:")
        check(run("--dump-ir", "--", cpp), 1, diagnostic=b"Usage:")
        check(run("-O0", "-O1", "--", cpp), 1, diagnostic=b"Usage:")
        check(run("--dump-token", "-O1", "--", cpp), 1, diagnostic=b"Usage:")
        check(run("--dump-ast", "-O1", "--", cpp), 1, diagnostic=b"Usage:")
        check(run("--dump-token", "-execute", "--", cpp), 1, diagnostic=b"Usage:")
        check(
            run(stdin=b"print(010);\n"), 1, diagnostic=b"leading-zero integer literal"
        )
        check(run(stdin=b"int x = ;\n"), 1, diagnostic=b"expected an expression")
        check(
            run(stdin=b"print(missing);\n"),
            1,
            diagnostic=b"use of undeclared identifier",
        )
        check(run("-x", "invalid.cpp"), 1, diagnostic=b"cannot open source")
        (directory / "invalid.cpp").write_text("print(missing);\n", encoding="ascii")
        check(run("-x", "invalid.cpp"), 1, diagnostic=b"use of undeclared identifier")

        tokens = run("--dump-token", stdin=b"int x = ;\n")
        check(tokens, 0, stdout=tokens.stdout)
        if (
            b'lexeme = "int"\n' not in tokens.stdout
            or b'lexeme = ";"\n' not in tokens.stdout
        ):
            raise AssertionError(f"missing token output: {tokens.stdout!r}")

        source = "-fixture with spaces.tac"
        (directory / source).write_text("print 42\n", encoding="ascii")
        (directory / "invalid.tac").write_text("goto L0\n", encoding="ascii")

        tac_asm = run("--", source)
        check(tac_asm, 0, stdout=tac_asm.stdout)
        if b"    .text\n" not in tac_asm.stdout or b"call __print_int\n" not in tac_asm.stdout:
            raise AssertionError(f"missing .tac assembly fragment output: {tac_asm.stdout!r}")
        if b"_start" in tac_asm.stdout or b"ecall" in tac_asm.stdout:
            raise AssertionError(f"unexpected wrapper in .tac fragment: {tac_asm.stdout!r}")

        for args in (
            ("-x",),
            ("--execute", "a.tac", "b.tac"),
            ("--dump-ast", "-x", source),
            ("-x", "--execute", source),
            ("-O0", "--", source),
            ("-O1", "--", source),
            ("-x", "-O0", "--", source),
            ("-x", "-O1", "--", source),
            ("--dump-token", "--", source),
            ("--dump-ast", "--", source),
            ("--dump-tac", "--", source),
        ):
            check(run(*args), 1, diagnostic=b"Usage:")
        check(run("-x", "missing.tac"), 1, diagnostic=b"cannot open source")
        check(
            run("-x", "invalid.tac"), 1, diagnostic=b"1:6: error: undefined TAC label"
        )
        check(run("-x", "--", source), 1, diagnostic=b"Unable to start llvm-mc")

        write_tool(tools / "llvm-mc", "exit 0")
        write_tool(tools / "ld.lld", "exit 0")
        check(
            run("-x", "--", source),
            1,
            diagnostic=b"Unable to start qemu-riscv32-static",
        )

        write_tool(tools / "qemu-riscv32-static", "printf 'guest\\n'\nexit 37")
        check(run("--execute", "--", source), 37, stdout=b"guest\n")
        check(run("-execute", "--", cpp), 37, stdout=b"guest\n")
        check(run("-O1", "-execute", "--", cpp), 37, stdout=b"guest\n")
        check(run("-x", "-O1", "--", cpp), 37, stdout=b"guest\n")

        write_tool(tools / "ld.lld", "exit 9")
        check(run("-x", "--", source), 1, diagnostic=b"RV32IM link failed")
        write_tool(tools / "llvm-mc", "exit 9")
        check(run("-x", "--", source), 1, diagnostic=b"RV32IM assembly failed")

        if list(directory.glob("int3402e-*")):
            raise AssertionError("the compiler left temporary artifacts behind")


if __name__ == "__main__":
    main(sys.argv[1])
