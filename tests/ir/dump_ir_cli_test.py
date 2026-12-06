import subprocess
import sys
import tempfile
from pathlib import Path


def check(result, status, stdout=b"", diagnostic=None, forbidden=()):
    stderr_ok = (
        result.stderr == b"" if diagnostic is None else diagnostic in result.stderr
    )
    forbidden_hit = any(item in result.stderr for item in forbidden)
    if (
        (result.returncode, result.stdout) != (status, stdout)
        or not stderr_ok
        or forbidden_hit
    ):
        raise AssertionError(
            f"{result.args!r} returned {result.returncode}\n"
            f"stdout: {result.stdout!r}\nstderr: {result.stderr!r}"
        )


def main(compiler):
    with tempfile.TemporaryDirectory(prefix="int3402e DumpIr ") as temporary:
        directory = Path(temporary)

        def run(*args, stdin=b""):
            return subprocess.run(
                [compiler, *args],
                check=False,
                input=stdin,
                cwd=directory,
                capture_output=True,
                timeout=5,
            )

        source = "-fixture with spaces.cpp"
        valid_program = b"int x = 1 + 2;\nprint(x);\n"
        expected_tac = b"t0 = add 1 2\nx.1 = t0\nprint x.1\n"

        (directory / source).write_bytes(valid_program)
        (directory / "empty.cpp").write_bytes(b"")
        (directory / "empty.tac").write_bytes(b"")
        (directory / "syntax_err.cpp").write_text(
            "int x = ;\nprint(x);\n", encoding="ascii"
        )
        (directory / "lex_parse_err.cpp").write_text(
            "int a = @;\nint b = ;\nprint(a);\n", encoding="ascii"
        )
        (directory / "sema_err.cpp").write_text(
            "int x = true;\nprint(y);\n", encoding="ascii"
        )

        for args in (
            ("--dump-ir", source),
            ("--dump-ast", "--dump-tac", source),
            ("--dump-tac", "--dump-ast", source),
            ("--dump-tac", "-x", source),
            ("--dump-tac", "--execute", source),
            ("--dump-tac", "--dump-tac", source),
            ("--dump-tac", "a.cpp", "b.cpp"),
            ("-O0", "-O1", "--dump-tac", source),
            ("-O1", "-O1", "--dump-tac", source),
            ("--dump-tac", "empty.tac"),
            ("--dump-ast", "-O0", source),
            ("--dump-ast", "-O1", source),
            ("--dump-token", "-O0", source),
            ("--dump-token", "-O1", source),
        ):
            check(run(*args), 1, diagnostic=b"Usage:")

        check(run("--dump-tac", "missing.cpp"), 1, diagnostic=b"cannot open source")
        check(run("--dump-tac", "--", source), 0, stdout=expected_tac)
        check(run("--dump-tac", "-O0", "--", source), 0, stdout=expected_tac)
        check(run("--dump-tac", "-O1", "--", source), 0, stdout=b"print 3\n")
        check(run("-O1", "--dump-tac", stdin=valid_program), 0, stdout=b"print 3\n")
        check(run("--dump-tac", stdin=valid_program), 0, stdout=expected_tac)
        check(run("--dump-tac", "empty.cpp"), 0, stdout=b"")
        check(run("--dump-tac"), 0, stdout=b"")

        check(
            run("--dump-tac", "syntax_err.cpp"),
            1,
            diagnostic=b"expected an expression",
            forbidden=(b"use of undeclared identifier", b"ICE:"),
        )
        check(
            run("--dump-tac", "lex_parse_err.cpp"),
            1,
            diagnostic=b"expected an expression",
            forbidden=(b"use of undeclared identifier", b"ICE:"),
        )
        check(
            run("--dump-tac", "sema_err.cpp"),
            1,
            diagnostic=b"use of undeclared identifier 'y'",
            forbidden=(b"ICE:",),
        )


if __name__ == "__main__":
    main(sys.argv[1])
