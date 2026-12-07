import json
import os
import subprocess
import sys
import tempfile
from pathlib import Path


def run(compiler, source, *flags, status):
    result = subprocess.run(
        [compiler, *flags, str(source)],
        cwd=source.parent.parent,
        env={**os.environ, "PATH": ""},
        capture_output=True,
        check=False,
        timeout=5,
    )
    assert (result.returncode, result.stdout) == (status, b""), result
    return result


def read_log(source, status):
    report = json.loads(source.with_suffix(".log").read_text(encoding="utf-8"))
    assert set(report) == {"source", "status", "errors", "symbols", "tac"}, report
    assert (report["source"], report["status"]) == (source.name, status), report
    return report


def main(compiler):
    with tempfile.TemporaryDirectory(prefix="int3402e compile ") as temporary:
        directory = Path(temporary) / "sources"
        directory.mkdir()

        source = directory / 'tệp "mẫu" \\.cpp'
        source.write_text(
            "int x = 2;\n"
            "if (x > 1) {\n"
            "    int x = 3;\n"
            "    print(x + 1);\n"
            "} else {\n"
            "    bool ready = false;\n"
            "    print(0);\n"
            "}\n"
            "print(x);\n",
            encoding="utf-8",
        )
        result = run(compiler, source, status=0)
        assert not result.stderr, result
        report = read_log(source, "success")
        assert report["errors"] == [], report
        assert report["symbols"] == [
            {"id": "x.1", "name": "x", "type": "int", "scope": "S0", "line": 1},
            {"id": "x.2", "name": "x", "type": "int", "scope": "S1", "line": 3},
            {"id": "ready.3", "name": "ready", "type": "bool", "scope": "S2", "line": 6},
        ], report
        assert report["tac"] == [
            ["ASSIGN", 2, None, "x.1"],
            ["GT", "x.1", 1, "t0"],
            ["IF_FALSE", "t0", None, "L0"],
            ["ASSIGN", 3, None, "x.2"],
            ["ADD", "x.2", 1, "t1"],
            ["PRINT", "t1", None, None],
            ["GOTO", None, None, "L1"],
            ["LABEL", None, None, "L0"],
            ["ASSIGN", 0, None, "ready.3"],
            ["PRINT", 0, None, None],
            ["LABEL", None, None, "L1"],
            ["PRINT", "x.1", None, None],
        ], report
        tac = source.with_suffix(".tac").read_text(encoding="utf-8")
        assert "x.2 = 3\n" in tac and "print x.1\n" in tac, tac
        asm = source.with_suffix(".s").read_text(encoding="utf-8")
        assert "_start:" in asm and "__print_int:" in asm, asm
        assert set(directory.iterdir()) == {
            source, source.with_suffix(".tac"), source.with_suffix(".s"), source.with_suffix(".log")
        }

        run(compiler, source, "-O1", status=0)
        report = read_log(source, "success")
        assert report["tac"] == [["PRINT", 4, None, None], ["PRINT", 2, None, None]], report
        assert source.with_suffix(".tac").read_text(encoding="utf-8") == "print 4\nprint 2\n"

        previous_tac = source.with_suffix(".tac").read_bytes()
        previous_asm = source.with_suffix(".s").read_bytes()
        source.write_text("print(missing);\n", encoding="utf-8")
        run(compiler, source, status=1)
        assert read_log(source, "failed")["tac"] is None
        assert source.with_suffix(".tac").read_bytes() == previous_tac
        assert source.with_suffix(".s").read_bytes() == previous_asm

        empty = directory / "empty.cpp"
        empty.touch()
        run(compiler, empty, status=0)
        report = read_log(empty, "success")
        assert report["symbols"] == report["tac"] == [], report

        cases = (
            ("missing", None, [("OTH", None)], None),
            ("lex", b"@;\n\xff;\n", [("LEX", 1), ("LEX", 2)], None),
            ("syntax", b"int x = ;\nprint(x);\n", [("SYN", 1)], None),
            (
                "sema",
                b"int x = 1;\nprint(missing);\nx = true;\n",
                [("SEM", 2), ("SEM", 3)],
                [{"id": "x.1", "name": "x", "type": "int", "scope": "S0", "line": 1}],
            ),
        )
        for stem, content, expected_errors, symbols in cases:
            source = directory / (stem + ".cpp")
            if content is not None:
                source.write_bytes(content)
            run(compiler, source, status=1)
            report = read_log(source, "failed")
            errors = [(error["code"], error["line"]) for error in report["errors"]]
            if stem == "lex":
                assert all(code in {"LEX", "SYN"} for code, _ in errors), report
                errors = [error for error in errors if error[0] == "LEX"]
            assert errors == expected_errors, report
            assert report["symbols"] == symbols and report["tac"] is None, report
            assert not source.with_suffix(".tac").exists()
            assert not source.with_suffix(".s").exists()

        source = directory / "blocked.cpp"
        source.write_text("print(42);\n", encoding="utf-8")
        source.with_suffix(".s").mkdir()
        run(compiler, source, status=1)
        report = read_log(source, "failed")
        (error,) = report["errors"]
        assert (error["code"], error["line"]) == ("CDG", None), report
        assert report["tac"] == [["PRINT", 42, None, None]], report
        assert source.with_suffix(".tac").read_text(encoding="utf-8") == "print 42\n"
        assert source.with_suffix(".s").is_dir()
        assert not list(directory.glob(".int3402e-*"))


if __name__ == "__main__":
    main(sys.argv[1])
