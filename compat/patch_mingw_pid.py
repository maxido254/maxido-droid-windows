#!/usr/bin/env python3
"""Patch MinGW-w64 winpthreads' public pid_t declaration for ART's 32-bit ABI.

MinGW-w64's CRT can expose a 64-bit pid_t on Win64 even though Win32 process
IDs and getpid() are 32-bit. winpthreads also declares pid_t in
pthread_compat.h, independently of sys/types.h. The prior Step 10 header shim
only guarded sys/types.h, so it could still conflict with this second typedef.

This script edits only the selected MinGW include tree, refuses unknown header
layouts, and then runs a compiler preflight that includes both headers.
"""
from __future__ import annotations

import argparse
import pathlib
import re
import subprocess
import sys


WIN64_PID_BLOCK = re.compile(
    r"#\s*if(?:def)?\s+_WIN64\s*\n"
    r"\s*typedef\s+(?:__int64|long\s+long|int64_t)\s+pid_t\s*;\s*\n"
    r"\s*#\s*else\s*\n"
    r"\s*typedef\s+int\s+pid_t\s*;\s*\n"
    r"\s*#\s*endif",
    re.MULTILINE,
)


def rewrite_pthread_compat(source: str) -> tuple[str, bool]:
    """Return the updated header text and whether a change was made."""
    updated, count = WIN64_PID_BLOCK.subn("typedef int pid_t;", source, count=1)
    if count:
        return updated, True

    # Accept a header whose Win64 branch already uses int (or whose typedef is
    # unconditionally int), but never silently accept an unknown 64-bit alias.
    if re.search(r"typedef\s+(?:__int64|long\s+long|int64_t)\s+pid_t\s*;", source):
        raise ValueError(
            "pthread_compat.h contains a 64-bit pid_t declaration in an "
            "unrecognized form; refusing to edit it automatically"
        )
    if re.search(r"typedef\s+int\s+pid_t\s*;", source):
        return source, False
    raise ValueError("could not find a recognized pid_t typedef in pthread_compat.h")


def include_search_paths(compiler: str) -> list[pathlib.Path]:
    proc = subprocess.run(
        [compiler, "-E", "-x", "c", "-v", "-"],
        input="\n",
        text=True,
        capture_output=True,
        timeout=20,
        check=False,
    )
    diagnostics = proc.stderr + "\n" + proc.stdout
    match = re.search(
        r"#include <\.\.\.> search starts here:\s*\n(.*?)\nEnd of search list\.",
        diagnostics,
        re.DOTALL,
    )
    if not match:
        raise RuntimeError(
            f"unable to obtain include search path from {compiler!r}: "
            f"{diagnostics[-2000:]}"
        )
    paths: list[pathlib.Path] = []
    for raw in match.group(1).splitlines():
        value = raw.strip().replace(" (framework directory)", "")
        if value:
            path = pathlib.Path(value)
            if path.is_dir() and path not in paths:
                paths.append(path)
    return paths


def compile_preflight(compiler: str) -> None:
    source = r"""
#include <stdint.h>
#include <sys/types.h>
#include <pthread.h>
#include <unistd.h>
_Static_assert(sizeof(pid_t) == sizeof(int32_t), "ART pid_t must be 32-bit");
_Static_assert(sizeof(_pid_t) == sizeof(int32_t), "CRT _pid_t must be 32-bit");
int main(void) { pthread_t t; pthread_key_t k; (void)t; (void)k; return getpid() <= 0; }
"""
    compatibility_header = pathlib.Path(__file__).with_name("win_types.h").resolve()
    proc = subprocess.run(
        [compiler, "-std=c11", "-pthread", "-include", str(compatibility_header),
         "-x", "c", "-fsyntax-only", "-"],
        input=source,
        text=True,
        capture_output=True,
        timeout=20,
        check=False,
    )
    if proc.returncode:
        raise RuntimeError("MinGW pid_t/pthread preflight failed:\n" + (proc.stderr or proc.stdout))


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--compiler", default="gcc", help="MinGW C compiler")
    parser.add_argument(
        "--include-dir",
        type=pathlib.Path,
        action="append",
        default=[],
        help="explicit include directory to search (may be repeated)",
    )
    args = parser.parse_args()

    paths = list(args.include_dir) or include_search_paths(args.compiler)
    candidates = [path / "pthread_compat.h" for path in paths]
    header = next((p for p in candidates if p.is_file()), None)
    if header is None:
        raise RuntimeError(
            "could not find pthread_compat.h in compiler include search paths: "
            + ", ".join(str(p) for p in paths)
        )

    old = header.read_text(encoding="utf-8")
    new, changed = rewrite_pthread_compat(old)
    if changed:
        header.write_text(new, encoding="utf-8", newline="\n")
        print(f"Patched {header}: Win64 pthread pid_t is now int (32-bit)")
    else:
        print(f"Already compatible: {header}")

    compile_preflight(args.compiler)
    print("MinGW pid_t + pthread preflight: PASS")
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except (OSError, ValueError, RuntimeError, subprocess.TimeoutExpired) as exc:
        print(f"MinGW pid_t patch failed: {exc}", file=sys.stderr)
        raise SystemExit(2)
