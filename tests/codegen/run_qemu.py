import argparse
import json
import os
from pathlib import Path
import shutil
import signal
import subprocess
import sys
import tempfile


EXECUTION_TIMEOUT = 30
LOOP_TIMEOUT = 5


def build_source(compiler, source, directory):
    assembly = directory / "program.s"
    obj = directory / "program.o"
    executable = directory / "program"

    with assembly.open("wb") as output:
        subprocess.run([compiler, "-S", source], stdout=output, check=True, timeout=10)
    subprocess.run(["llvm-mc", "-triple=riscv32-unknown-linux-gnu", "-mattr=+m",
                    "-filetype=obj", assembly, "-o", obj], check=True, timeout=10)
    subprocess.run(["ld.lld", "-m", "elf32lriscv", obj, "-o", executable],
                   check=True, timeout=10)
    qemu = shutil.which("qemu-riscv32") or shutil.which("qemu-riscv32-static")
    if qemu is None:
        raise RuntimeError("qemu-riscv32 or qemu-riscv32-static is required")
    return [qemu, executable]


def run_case(command, expected, directory):
    expected_stdout = expected["stdout"].encode("utf-8")
    expected_exit = expected["exit_code"]
    timeout = LOOP_TIMEOUT if expected_exit is None else EXECUTION_TIMEOUT
    with subprocess.Popen(command, stdout=subprocess.PIPE,
                          stderr=subprocess.PIPE, start_new_session=True,
                          env={**os.environ, "TMPDIR": str(directory)}) as child:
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
        raise RuntimeError(f"exit code {exit_code!r}, expected {expected_exit!r} "
                           f"(None means timeout after {timeout}s)\n"
                           f"stdout ({len(stdout)} bytes): {stdout[:4096]!r}\n"
                           f"expected stdout: {expected_stdout!r}\n"
                           f"stderr: {stderr[:4096]!r}")


def main():
    parser = argparse.ArgumentParser(description="Run an RV32IM fixture in QEMU.")
    parser.add_argument("compiler", type=Path)
    parser.add_argument("fixture", type=Path, nargs="?", help="TAC file (defaults to a long branch test)")
    parser.add_argument("--source", action="store_true", help="Compile a MiniC++ fixture with -S")
    args = parser.parse_args()
    if args.source and args.fixture is None:
        parser.error("--source requires a MiniC++ fixture")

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
                source.write_text("ifFalse 0 goto L0\n" + "t0 = 1\nt0 = 2\n" * 135_000
                                  + "print 99\nL0:\nprint 42\n", encoding="ascii")
                expected = {"stdout": "42\n", "exit_code": 0}
            else:
                expected = json.loads(source.with_suffix(".expected").read_text(encoding="utf-8"))
            command = (build_source(args.compiler, source, directory) if args.source
                       else [args.compiler, mode, source])
            run_case(command, expected, directory)
    except (OSError, RuntimeError, ValueError, KeyError, subprocess.SubprocessError) as error:
        print(f"FAIL {name}: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
