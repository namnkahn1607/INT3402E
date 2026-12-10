import argparse
import json
import subprocess
import sys
import tempfile
from pathlib import Path

SHIM = r"""#include <iostream>
#include <limits>

static_assert(std::numeric_limits<int>::digits == 31);

void print(int value) { std::cout << value << '\n'; }
void print(bool value) { std::cout << value << '\n'; }
"""


def run_oracle(gpp, source, directory):
    wrapped = directory / "program.cpp"
    executable = directory / "program"
    location = json.dumps(str(source), ensure_ascii=False)
    wrapped.write_text(
        SHIM
        + f"int main() {{\n#line 1 {location}\n"
        + source.read_text(encoding="utf-8")
        + "\n}\n",
        encoding="utf-8",
    )
    build = subprocess.run(
        [gpp, "-std=c++20", "-O2", "-fwrapv", wrapped, "-o", executable],
        check=False,
        capture_output=True,
        timeout=15,
    )
    if build.returncode != 0:
        raise RuntimeError(
            f"g++ exited with {build.returncode}\n"
            f"{build.stderr.decode(errors='replace')}"
        )
    return subprocess.run([executable], check=False, capture_output=True, timeout=5)


def main():
    parser = argparse.ArgumentParser(
        description="Check one C/C++ subset fixture against g++."
    )
    parser.add_argument("gpp")
    parser.add_argument("fixture", type=Path)
    args = parser.parse_args()

    try:
        expected = json.loads(
            args.fixture.with_suffix(".expected").read_text(encoding="utf-8")
        )
        expected_stdout = expected["stdout"].encode("utf-8")
        expected_exit = expected["exit_code"]
        with tempfile.TemporaryDirectory(prefix="int3402e-oracle-") as temporary:
            result = run_oracle(args.gpp, args.fixture, Path(temporary))
        if (result.returncode, result.stdout) != (expected_exit, expected_stdout):
            raise RuntimeError(
                f"exit code {result.returncode}, expected {expected_exit}\n"
                f"stdout: {result.stdout[:4096]!r}\n"
                f"expected stdout: {expected_stdout!r}\n"
                f"stderr: {result.stderr[:4096]!r}"
            )
    except (
        OSError,
        RuntimeError,
        ValueError,
        KeyError,
        subprocess.TimeoutExpired,
    ) as error:
        print(f"FAIL {args.fixture.name}: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
