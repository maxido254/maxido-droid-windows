"""Unit tests for the compile-database based Windows probe."""
import pathlib
import tempfile
import unittest

from probe import load_compile_database, windows_probe_args
from compat.patch_mingw_pid import rewrite_pthread_compat


class ProbeArgumentTests(unittest.TestCase):
    def test_object_mode_uses_compiler_codegen_not_syntax_only(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = pathlib.Path(tmp)
            source = root / "art/runtime/sample.cc"
            source.parent.mkdir(parents=True)
            source.write_text("int main() { return 0; }\n")
            entry = {
                "directory": str(root),
                "file": str(source),
                "arguments": ["g++", "-DART_TARGET", "-c", str(source), "-o", "ignored.o"],
            }
            _, args = windows_probe_args(entry, compile_object=True)
            self.assertNotIn("-fsyntax-only", args)
            self.assertNotIn("-c", args)
            self.assertEqual(args[-1], str(source.resolve()))

    def test_mingw_pthread_pid_patch_rewrites_win64_alias(self):
        original = """#ifdef _WIN64
 typedef __int64 pid_t;
#else
 typedef int pid_t;
#endif
"""
        patched, changed = rewrite_pthread_compat(original)
        self.assertTrue(changed)
        self.assertIn("typedef int pid_t;", patched)
        self.assertNotIn("__int64 pid_t", patched)
        second, changed_again = rewrite_pthread_compat(patched)
        self.assertFalse(changed_again)
        self.assertEqual(second, patched)

    def test_mingw_pthread_patch_refuses_unknown_pid_type(self):
        with self.assertRaises(ValueError):
            rewrite_pthread_compat("typedef long long pid_t; /* unusual */\n")

    def test_uses_captured_flags_and_removes_linux_identity(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = pathlib.Path(tmp)
            source = root / "art/runtime/sample.cc"
            source.parent.mkdir(parents=True)
            source.write_text("int main() { return 0; }\n")
            entry = {
                "directory": str(root),
                "file": str(source),
                "arguments": [
                    "/usr/bin/g++", "-DART_TARGET", "-D__linux__", "-Dlinux",
                    "-D__unix__=1", "-openmp", "-I", str(root / "generated"), "-I", "/usr/include/glib-2.0",
                    "-isystem", "/usr/local/include", "-pthread", "-std=gnu++17", "-c",
                    str(source), "-o", str(root / "sample.o"), "-MD",
                    "-MF", str(root / "sample.d"),
                ],
            }
            cwd, args = windows_probe_args(entry)
            self.assertEqual(cwd, root.resolve())
            self.assertIn("-DART_TARGET", args)
            self.assertIn("-std=gnu++17", args)
            self.assertIn("-fsyntax-only", args)
            self.assertNotIn("-D__linux__", args)
            self.assertNotIn("-Dlinux", args)
            self.assertNotIn("-c", args)
            self.assertNotIn("-o", args)
            self.assertNotIn("/usr/include/glib-2.0", args)
            self.assertNotIn("/usr/local/include", args)
            self.assertIn("-pthread", args)
            self.assertIn("-openmp", args)
            self.assertNotIn("-D__unix__=1", args)
            self.assertEqual(args[-1], str(source.resolve()))

    def test_removes_all_linux_and_unix_identity_defines(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = pathlib.Path(tmp)
            source = root / "art/runtime/sample.cc"
            source.parent.mkdir(parents=True)
            source.write_text("int main() { return 0; }\n")
            entry = {
                "directory": str(root),
                "file": str(source),
                "arguments": [
                    "g++", "-D__linux__", "-Dlinux", "-D__unix__", "-Dunix",
                    "-DART_FEATURE_X", str(source), "-c",
                ],
            }
            _, args = windows_probe_args(entry)
            for define in ("-D__linux__", "-Dlinux", "-D__unix__", "-Dunix"):
                self.assertNotIn(define, args)
            self.assertIn("-DART_FEATURE_X", args)

    def test_rejects_compile_database_with_no_art_translation_units(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = pathlib.Path(tmp) / "art_standalone"
            root.mkdir(parents=True)
            source = root / "tools/host_tool.cc"
            source.parent.mkdir(parents=True)
            source.write_text("// host tool\n")
            db = pathlib.Path(tmp) / "compile_commands.json"
            db.write_text(__import__("json").dumps([
                {"directory": str(root), "file": str(source), "arguments": ["g++", str(source), "-c"]}
            ]))
            with self.assertRaisesRegex(ValueError, "no ART translation units"):
                load_compile_database(db, root)

    def test_selects_only_art_core_sources(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = pathlib.Path(tmp) / "art_standalone"
            a = root / "art/runtime/a.cc"
            b = root / "art/runtime/a_test.cc"
            c = root / "other/not_art.cc"
            for p in (a, b, c):
                p.parent.mkdir(parents=True, exist_ok=True)
                p.write_text("// source\n")
            db = pathlib.Path(tmp) / "compile_commands.json"
            db.write_text(__import__("json").dumps([
                {"directory": str(root), "file": str(p), "arguments": ["g++", str(p), "-c"]}
                for p in (a, b, c)
            ]))
            selected = load_compile_database(db, root)
            self.assertEqual(len(selected), 1)
            self.assertEqual(pathlib.Path(selected[0]["file"]), a)


if __name__ == "__main__":
    unittest.main()
