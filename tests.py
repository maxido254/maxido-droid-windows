"""Smoke tests for the deliberately small experimental DEX interpreter.

Kept as a runnable script for compatibility with the original project. The
main guard is important: unittest discovery imports modules named ``tests``;
importing this file must not execute the subprocess suite or call sys.exit.
"""
import subprocess
import sys

CASES = [
    ('sum 100', 5050),
    ('mix -7 100', 150),
    ('squares 10', 385),
    ('fib 15', 610),
    ('count 5', 10),
]


def main() -> int:
    failed = 0
    for case, expected in CASES:
        process = subprocess.run(
            [sys.executable, 'run.py', 'test.dex', 'Test', *case.split()],
            capture_output=True,
            text=True,
            check=False,
        )
        actual = process.stdout.strip()
        ok = process.returncode == 0 and actual == str(expected)
        failed += not ok
        print('PASS' if ok else 'FAIL', case, actual, process.stderr.strip())
    return 1 if failed else 0


if __name__ == '__main__':
    raise SystemExit(main())
