import argparse
import json
import os
import signal
import subprocess
import sys
import tempfile
from pathlib import Path

EXECUTION_TIMEOUT = 30
LOOP_TIMEOUT = 5


def run_case(command, expected, directory):
    expected_stdout = expected["stdout"].encode("utf-8")
    expected_exit = expected["exit_code"]
    timeout = LOOP_TIMEOUT if expected_exit is None else EXECUTION_TIMEOUT
    with subprocess.Popen(
        command,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        start_new_session=True,
        env={**os.environ, "TMPDIR": str(directory)},
    ) as child:
        try:
            stdout, stderr = child.communicate(timeout=timeout)
            exit_code = child.returncode
        except subprocess.TimeoutExpired:
            # Shut down the compiler and any tool it spawned before deleting TMPDIR.
            try:
                os.killpg(child.pid, signal.SIGKILL)
            except ProcessLookupError:
                pass
            stdout, stderr = child.communicate()
            exit_code = None

    if (exit_code, stdout) != (expected_exit, expected_stdout):
        raise RuntimeError(
            f"exit code {exit_code!r}, expected {expected_exit!r} "
            f"(None means timeout after {timeout}s)\n"
            f"stdout ({len(stdout)} bytes): {stdout[:4096]!r}\n"
            f"expected stdout: {expected_stdout!r}\n"
            f"stderr: {stderr[:4096]!r}"
        )


def main():
    parser = argparse.ArgumentParser(description="Run an RV32IM fixture in QEMU.")
    parser.add_argument("compiler", type=Path)
    parser.add_argument(
        "fixture",
        type=Path,
        nargs="?",
        help="C/C++ subset source or TAC fixture (defaults to a long branch test)",
    )
    parser.add_argument(
        "--opt",
        choices=("O0", "O1"),
        help="Optimization flag to pass when executing a source fixture",
    )
    args = parser.parse_args()

    source = args.fixture
    name = source.stem if source is not None else "far_branch"
    try:
        with tempfile.TemporaryDirectory(prefix=f"int3402e-{name}-") as temporary:
            directory = Path(temporary)
            mode = "-x"
            if source is None:
                mode = "--execute"
                source = directory / "far_branch.tac"
                # Allow as little as one 4-byte instruction per copy and still exceed JAL's range.
                source.write_text(
                    "ifFalse 0 goto L0\n"
                    + "t0 = 1\nt0 = 2\n" * 135_000
                    + "print 99\nL0:\nprint 42\n",
                    encoding="ascii",
                )
                expected = {"stdout": "42\n", "exit_code": 0}
            else:
                expected = json.loads(
                    source.with_suffix(".expected").read_text(encoding="utf-8")
                )
            command = [args.compiler, mode]
            if args.opt is not None:
                command.append(f"-{args.opt}")
            command.append(source)
            run_case(command, expected, directory)
    except (OSError, RuntimeError, ValueError, KeyError) as error:
        print(f"FAIL {name}: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
