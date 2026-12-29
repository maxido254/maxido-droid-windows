"""Cross-compile ART translation units using captured compiler invocations.

The upstream ATL CMake target invokes ART's separate Make build as a custom
command, so CMake does not generate ART's compile database. Capture that nested
build with Bear first, then run this diagnostic probe. This is not a substitute
for a Windows-native configure, link, runtime, or APK test.
"""
from __future__ import annotations

import argparse
import collections
import concurrent.futures
import json
import os
import pathlib
import re
import shlex
import shutil
import subprocess
import sys
import tempfile
from typing import Any

SOURCE_SUFFIXES = {".cc", ".cpp", ".cxx"}
TARGET_DIRS = ("art/libartbase", "art/libdexfile", "art/runtime")

# Host OS defines from the Linux compile database must not override MinGW's
# own platform macros. Keep ART feature/target defines; remove only Linux OS
# identity macros so Windows branches can be selected by the Windows compiler.
LINUX_IDENTITY_MACROS = {
    "linux", "__linux__", "LINUX", "__linux", "__gnu_linux__",
    "unix", "__unix", "__unix__",
}


def _same_path(token: str, source: pathlib.Path, cwd: pathlib.Path) -> bool:
    try:
        candidate = pathlib.Path(token)
        if not candidate.is_absolute():
            candidate = cwd / candidate
        return candidate.resolve() == source.resolve()
    except (OSError, RuntimeError, ValueError):
        return False


def _command_tokens(entry: dict[str, Any]) -> list[str]:
    if isinstance(entry.get("arguments"), list):
        return [str(x) for x in entry["arguments"]]
    command = entry.get("command")
    if not isinstance(command, str):
        raise ValueError("compile command entry has neither 'arguments' nor 'command'")
    return shlex.split(command, posix=(os.name != "nt"))


def windows_probe_args(
    entry: dict[str, Any], *, compile_object: bool = False
) -> tuple[pathlib.Path, list[str]]:
    """Return working directory and flags for a Windows TU probe.

    Syntax-only mode is useful for quick diagnostics. Object mode invokes the
    compiler's code generator and is the stronger Step 13 acceptance check.
    """
    cwd = pathlib.Path(entry.get("directory", ".")).resolve()
    source_value = pathlib.Path(entry["file"])
    source = source_value if source_value.is_absolute() else cwd / source_value
    source = source.resolve()
    tokens = _command_tokens(entry)
    if not tokens:
        raise ValueError("empty compile command")

    flags: list[str] = []
    dependency_options = {"-o", "-MF", "-MT", "-MQ"}
    ignored_exact = {"-c", "-MD", "-MMD", "-MP", "-MG"}

    command_flags = tokens[1:]
    i = 0
    while i < len(command_flags):
        token = command_flags[i]
        if token in dependency_options:
            i += 2
            continue
        if token in {"-I", "-isystem", "-iquote"}:
            include_path = command_flags[i + 1] if i + 1 < len(command_flags) else ""
            normalized = include_path.replace("\\", "/")
            host_path = normalized.startswith(("/usr/include", "/usr/local/include", "/usr/lib", "/lib/"))
            if not host_path:
                flags.extend([token, include_path])
            i += 2
            continue
        if token in ignored_exact:
            i += 1
            continue
        if token.startswith("-D") and token[2:].split("=", 1)[0] in LINUX_IDENTITY_MACROS:
            i += 1
            continue
        if token.startswith(("-MF", "-MT", "-MQ")) and len(token) > 3:
            i += 1
            continue
        if token.startswith(("-I/usr/include", "-I/usr/local/include", "-I/usr/lib", "-I/lib/")):
            i += 1
            continue
        if token.startswith(("-isystem/usr/include", "-isystem/usr/local/include", "-isystem/usr/lib", "-isystem/lib/")):
            i += 1
            continue
        # Drop joined output-file forms such as -o/path/file.o, but do not
        # mistake valid compiler flags like -openmp for an output option.
        if token.startswith("-o") and len(token) > 2 and (
            "/" in token[2:] or "\\" in token[2:]
            or token.lower().endswith((".o", ".obj", ".out", ".exe", ".d"))
        ):
            i += 1
            continue
        if token.startswith("--sysroot="):
            i += 1
            continue
        if token == "--sysroot":
            i += 2
            continue
        if _same_path(token, source, cwd):
            i += 1
            continue
        flags.append(token)
        i += 1

    # Prevent host-target CPU selection and code-generation output from leaking
    # into a syntax probe. Keep architecture-independent warning/feature flags.
    filtered: list[str] = []
    for token in flags:
        if token in {"-march=native", "-mcpu=native", "-mtune=native"}:
            continue
        if token.startswith(("-Wl,", "-fuse-ld=")):
            continue
        filtered.append(token)
    if not compile_object:
        filtered.append("-fsyntax-only")
    return cwd, filtered + [str(source)]


def load_compile_database(path: pathlib.Path, source_root: pathlib.Path) -> list[dict[str, Any]]:
    raw = json.loads(path.read_text(encoding="utf-8"))
    if not isinstance(raw, list):
        raise ValueError("compile_commands.json must contain a JSON array")

    root = source_root.resolve()
    selected = []
    for entry in raw:
        if not isinstance(entry, dict) or "file" not in entry:
            continue
        cwd = pathlib.Path(entry.get("directory", ".")).resolve()
        source = pathlib.Path(entry["file"])
        if not source.is_absolute():
            source = cwd / source
        source = source.resolve()
        if source.suffix not in SOURCE_SUFFIXES:
            continue
        try:
            relative = source.relative_to(root).as_posix()
        except ValueError:
            continue
        if not relative.startswith(TARGET_DIRS):
            continue
        if re.search(r"(^|/)([^/]*_test|test_[^/]*)(/|\.|$)", relative):
            continue
        if re.search(r"/arch/(arm|mips)(/|$)|_(arm|arm64|mips|mips64|fuchsia|android)\.cc$", relative):
            continue
        selected.append(entry)

    if not selected:
        raise ValueError(
            f"no ART translation units found in {path}; expected sources below "
            + ", ".join(TARGET_DIRS)
        )
    return selected


def check_compiler(compiler: str, compat_dir: pathlib.Path) -> str:
    resolved = shutil.which(compiler) or compiler
    try:
        result = subprocess.run(
            [resolved, "-dumpmachine"], capture_output=True, text=True, timeout=15
        )
    except (OSError, subprocess.TimeoutExpired) as exc:
        raise RuntimeError(f"cannot execute Windows C++ compiler {compiler!r}: {exc}") from exc
    target = result.stdout.strip().lower()
    if result.returncode != 0 or not any(x in target for x in ("mingw", "windows", "w64")):
        raise RuntimeError(
            f"{resolved!r} does not report a Windows target triple (got {target or 'no target'}). "
            "Install/use x86_64-w64-mingw32-g++."
        )

    # ART stores the runtime thread/process identifier in 32-bit fields. Verify
    # the selected Windows C runtime before touching hundreds of translation
    # units; otherwise the same pid_t/layout assertion repeats across the tree.
    pid_header = compat_dir.resolve() / "win_types.h"
    if not pid_header.is_file():
        raise RuntimeError(f"required ART Windows type adapter not found: {pid_header}")
    smoke = subprocess.run(
        [resolved, "-I", str(compat_dir.resolve()), "-include", str(pid_header),
         "-std=c++17", "-pthread", "-x", "c++", "-fsyntax-only", "-"],
        input=("#include <sys/types.h>\n#include <stdint.h>\n#include <pthread.h>\n"
               "#include <malloc.h>\n#include <stdlib.h>\n"
               "static_assert(sizeof(pid_t) == sizeof(int32_t), \"Windows pid_t must be 32-bit for ART\");\n"
               "pthread_t thread; pthread_key_t key; pthread_mutex_t mutex; pthread_cond_t condition;\n"
               "void aligned_api_smoke() { void *p = _aligned_malloc(256, 64); _aligned_free(p); }\n"),
        capture_output=True, text=True, timeout=15,
    )
    if smoke.returncode != 0:
        detail = (smoke.stderr or smoke.stdout).strip().splitlines()
        raise RuntimeError(
            "Windows compiler/C runtime does not expose a 32-bit pid_t required by ART. "
            "Fix the toolchain boundary before running the full probe.\n" + "\n".join(detail[-8:])
        )
    print("Windows pid_t ABI preflight: 32-bit PASS")
    print("Windows pthread/TLS headers preflight: PASS")
    print("Windows paired aligned allocator declarations preflight: PASS")
    return resolved


def compile_one(
    item: tuple[int, dict[str, Any]],
    compiler: str,
    compat_dir: pathlib.Path | None,
    extra_includes: list[pathlib.Path],
    *,
    compile_objects: bool = False,
    object_dir: pathlib.Path | None = None,
) -> dict[str, Any]:
    index, entry = item
    try:
        cwd, args = windows_probe_args(entry, compile_object=compile_objects)
        # Keep our POSIX adapters and Windows-target dependency headers ahead
        # of compiler defaults; never feed Linux /usr/include into MinGW.
        include_args = ([f"-I{compat_dir}", "-include", str(compat_dir / "win_types.h")]
                        if compat_dir is not None else [])
        include_args.extend(f"-I{directory}" for directory in extra_includes)
        args[0:0] = include_args
        if compile_objects:
            if object_dir is None:
                raise ValueError("object_dir is required when compile_objects=True")
            object_dir.mkdir(parents=True, exist_ok=True)
            object_path = object_dir / f"art-tu-{index:05d}.o"
            args.extend(["-c", "-o", str(object_path)])
        else:
            object_path = None
        result = subprocess.run(
            [compiler, *args],
            cwd=cwd,
            capture_output=True,
            text=True,
            errors="replace",
            timeout=90,
        )
        diagnostic = (result.stderr or result.stdout).strip()
        errors = [line.strip() for line in diagnostic.splitlines() if "error:" in line or "fatal error:" in line]
        object_compiled = object_path is not None and result.returncode == 0 and object_path.is_file()
        if compile_objects and result.returncode == 0 and not object_compiled:
            errors.append("compiler returned success but did not emit the requested object file")
        if object_path is not None and not object_compiled and object_path.exists():
            object_path.unlink()
        return {
            "index": index,
            "file": str(entry["file"]),
            "ok": result.returncode == 0 and (not compile_objects or object_compiled),
            "returncode": result.returncode,
            "errors": errors,
            "diagnostic": diagnostic[-12000:],
            "object_compiled": object_compiled,
            "object_file": str(object_path) if object_compiled and object_path is not None else None,
        }
    except subprocess.TimeoutExpired:
        return {"index": index, "file": str(entry.get("file", "?")), "ok": False,
                "returncode": 124, "errors": ["compiler timed out after 90 seconds"],
                "diagnostic": "compiler timed out after 90 seconds", "object_compiled": False,
                "object_file": None}
    except Exception as exc:  # keep a single bad command from hiding the rest
        return {"index": index, "file": str(entry.get("file", "?")), "ok": False,
                "returncode": 125, "errors": [str(exc)], "diagnostic": str(exc),
                "object_compiled": False, "object_file": None}


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--database", required=True, type=pathlib.Path,
                        help="compile_commands.json captured from ART's real build (for example with Bear)")
    parser.add_argument("--source-root", required=True, type=pathlib.Path,
                        help="root of thirdparty/art_standalone")
    parser.add_argument("--compiler", default=os.environ.get("CXX", "x86_64-w64-mingw32-g++-posix"))
    parser.add_argument("--compat-dir", type=pathlib.Path, default=pathlib.Path("compat"),
                        help="directory containing tested Windows POSIX compatibility headers")
    parser.add_argument("--extra-include-dir", action="append", type=pathlib.Path, default=[],
                        help="additional Windows-target dependency include directory; repeat as needed")
    parser.add_argument("--jobs", type=int, default=max(1, min(8, os.cpu_count() or 2)))
    parser.add_argument("--compile-objects", action="store_true",
                        help="compile real .o files instead of using -fsyntax-only")
    parser.add_argument("--object-dir", type=pathlib.Path,
                        help="keep generated object files in this directory (requires --compile-objects)")
    parser.add_argument("--report", type=pathlib.Path, default=pathlib.Path("probe-report.txt"))
    parser.add_argument("--json", type=pathlib.Path, default=pathlib.Path("probe-report.json"))
    args = parser.parse_args()

    if args.object_dir is not None and not args.compile_objects:
        parser.error("--object-dir requires --compile-objects")
    if not args.database.is_file():
        raise ValueError(f"compile database not found: {args.database}")
    if not args.source_root.is_dir():
        raise ValueError(f"ART source root not found: {args.source_root}")

    compiler = check_compiler(args.compiler, args.compat_dir)
    entries = load_compile_database(args.database, args.source_root)
    print(f"Windows compiler: {compiler}")
    print(f"Using captured ART compiler settings for {len(entries)} translation units")

    compat_dir = args.compat_dir.resolve() if args.compat_dir.is_dir() else None
    if compat_dir is None:
        print(f"Warning: compatibility header directory not found: {args.compat_dir}", file=sys.stderr)
    extra_includes = []
    for include_dir in args.extra_include_dir:
        if not include_dir.is_dir():
            raise ValueError(f"extra include directory not found: {include_dir}")
        extra_includes.append(include_dir.resolve())
    object_tmp = None
    if args.compile_objects:
        if args.object_dir is not None:
            object_dir = args.object_dir.resolve()
            object_dir.mkdir(parents=True, exist_ok=True)
        else:
            object_tmp = tempfile.TemporaryDirectory(prefix="art-win-objects-")
            object_dir = pathlib.Path(object_tmp.name)
    else:
        object_dir = None

    with concurrent.futures.ThreadPoolExecutor(max_workers=max(1, args.jobs)) as pool:
        results = list(pool.map(
            lambda x: compile_one(
                x, compiler, compat_dir, extra_includes,
                compile_objects=args.compile_objects, object_dir=object_dir
            ),
            enumerate(entries),
        ))
    # A caller-supplied object directory is intentionally retained for inspection.
    # Temporary output is only used when --object-dir was not requested.
    if object_tmp is not None:
        # The temporary directory is removed after the report is written; avoid
        # recording object paths that would no longer exist for the caller.
        for result in results:
            result["object_file"] = None

    failures = [r for r in results if not r["ok"]]
    counts = collections.Counter(
        re.sub(r"^.*?(?:fatal )?error:\s*", "", err)
        for result in failures for err in result["errors"]
    )
    lines = [
        "ART Windows cross-compile probe",
        f"Compiler: {compiler}",
        f"Translation units: {len(results)}",
        f"Passed: {len(results) - len(failures)}",
        f"Failed: {len(failures)}",
        f"Mode: {'object compilation (-c)' if args.compile_objects else 'syntax-only'}",
        f"Object directory: {args.object_dir.resolve() if args.object_dir else '(temporary; cleaned after run)' if args.compile_objects else '(not used)' }",
        "",
        "Most common diagnostics:",
    ]
    lines.extend(f"{count:5}  {message}" for message, count in counts.most_common(30))
    lines.extend(("", "Per-file errors:"))
    for result in failures:
        rel = result["file"]
        try:
            rel = str(pathlib.Path(rel).resolve().relative_to(args.source_root.resolve()))
        except (OSError, ValueError):
            pass
        lines.append(f"\n{rel}:")
        if result["errors"]:
            lines.extend(f"  {error}" for error in result["errors"])
        else:
            lines.append("  Compilation failed; see full diagnostic in JSON report.")
    args.report.parent.mkdir(parents=True, exist_ok=True)
    args.json.parent.mkdir(parents=True, exist_ok=True)
    args.report.write_text("\n".join(lines) + "\n", encoding="utf-8")
    args.json.write_text(json.dumps({
        "compiler": compiler,
        "translation_units": len(results),
        "passed": len(results) - len(failures),
        "failed": len(failures),
        "mode": "object" if args.compile_objects else "syntax-only",
        "diagnostic_groups": counts.most_common(),
        "results": results,
    }, indent=2), encoding="utf-8")

    print(f"{len(results) - len(failures)} of {len(results)} translation units pass; {len(failures)} fail")
    print("Most common diagnostics:")
    for message, count in counts.most_common(10):
        print(f"{count:5}  {message}")
    print(f"Reports: {args.report} and {args.json}")
    if object_tmp is not None:
        object_tmp.cleanup()
    return 1 if failures else 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except (OSError, ValueError, RuntimeError, json.JSONDecodeError) as exc:
        print(f"probe setup failed: {exc}", file=sys.stderr)
        raise SystemExit(2)
