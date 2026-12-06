import os
from pathlib import Path
import subprocess
import sys
import tempfile


def check(result, status, stdout=b"", diagnostic=None):
    stderr_ok = result.stderr == b"" if diagnostic is None else diagnostic in result.stderr
    if (result.returncode, result.stdout) != (status, stdout) or not stderr_ok:
        raise AssertionError(f"{result.args!r} returned {result.returncode}\n"
                             f"stdout: {result.stdout!r}\nstderr: {result.stderr!r}")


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
            return subprocess.run([compiler, *args], cwd=directory, env=environment,
                                  input=stdin, capture_output=True, timeout=5)

        source_program = b"int x = 6;\nprint(x * 7);\n"
        cpp = "-fixture with spaces.cpp"
        (directory / cpp).write_bytes(source_program)
        emitted = run("-S", "--", cpp)
        for fragment in (b"_start:\n", b"mul t0, t0, t1\n",
                         b"call __print_int\n", b".Lslot_var_x.1:\n"):
            if fragment not in emitted.stdout:
                raise AssertionError(f"missing {fragment!r} in generated assembly")
        check(emitted, 0, stdout=emitted.stdout)
        check(run("-S", stdin=source_program), 0, stdout=emitted.stdout)
        check(run("-S", "--dump-ir", cpp), 1, diagnostic=b"Usage:")
        check(run("-S", "-x", cpp), 1, diagnostic=b"Usage:")
        check(run("-S", stdin=b"print(010);\n"), 1, diagnostic=b"leading-zero integer literal")
        check(run("-S", stdin=b"int x = ;\n"), 1, diagnostic=b"expected an expression")
        check(run("-S", stdin=b"print(missing);\n"), 1,
              diagnostic=b"use of undeclared identifier")

        source = "-fixture with spaces.tac"
        (directory / source).write_text("print 42\n", encoding="ascii")
        (directory / "invalid.tac").write_text("goto L0\n", encoding="ascii")
        for args in (("-x",), ("--execute", "a.tac", "b.tac"),
                     ("--dump-ast", "-x", source), ("-x", "--execute", source)):
            check(run(*args), 1, diagnostic=b"Usage:")
        check(run("-x", "missing.tac"), 1, diagnostic=b"cannot open source")
        check(run("-x", "invalid.tac"), 1, diagnostic=b"1:6: error: undefined TAC label")
        check(run("-x", "--", source), 1, diagnostic=b"Unable to start llvm-mc")

        write_tool(tools / "llvm-mc", "exit 0")
        write_tool(tools / "ld.lld", "exit 0")
        check(run("-x", "--", source), 1, diagnostic=b"Unable to start qemu-riscv32-static")

        write_tool(tools / "qemu-riscv32-static", "printf 'guest\\n'\nexit 37")
        check(run("--execute", "--", source), 37, stdout=b"guest\n")

        write_tool(tools / "ld.lld", "exit 9")
        check(run("-x", "--", source), 1, diagnostic=b"RV32IM link failed")
        write_tool(tools / "llvm-mc", "exit 9")
        check(run("-x", "--", source), 1, diagnostic=b"RV32IM assembly failed")

        if list(directory.glob("int3402e-*")):
            raise AssertionError("the compiler left temporary artifacts behind")


if __name__ == "__main__":
    main(sys.argv[1])
