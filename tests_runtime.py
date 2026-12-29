"""Runtime identity smoke test for Main.java.

A desktop JVM run validates the Java test program only. The ART workflow has a
separate assertion that requires the VM to identify itself as Dalvik/ART.
"""
from __future__ import annotations

import pathlib
import re
import shutil
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parent


@unittest.skipUnless(shutil.which("javac") and shutil.which("java"), "JDK not installed")
class RuntimeIdentityTests(unittest.TestCase):
    def test_main_reports_the_actual_vm_and_result(self):
        with tempfile.TemporaryDirectory(prefix="apk-runner-java-") as temp:
            out = pathlib.Path(temp)
            compile_result = subprocess.run(
                ["javac", "--release", "8", "-d", str(out), str(ROOT / "Main.java")],
                text=True,
                capture_output=True,
                check=False,
            )
            self.assertEqual(compile_result.returncode, 0, compile_result.stderr)

            property_result = subprocess.run(
                ["java", "-XshowSettings:properties", "-version"],
                text=True,
                capture_output=True,
                check=False,
            )
            self.assertEqual(property_result.returncode, 0, property_result.stderr)
            settings = property_result.stderr + property_result.stdout
            match = re.search(r"^\s*java\.vm\.name\s*=\s*(.+?)\s*$", settings, re.MULTILINE)
            self.assertIsNotNone(match, settings)
            vm_name = match.group(1)
            expected_runtime = "ART (Dalvik)" if "dalvik" in vm_name.lower() else vm_name

            run_result = subprocess.run(
                ["java", "-cp", str(out), "Main"],
                text=True,
                capture_output=True,
                check=False,
            )
            self.assertEqual(run_result.returncode, 0, run_result.stderr)
            self.assertEqual(
                run_result.stdout.strip(),
                f"Hello from {expected_runtime}, sum = 5050",
            )
            if "dalvik" not in vm_name.lower():
                self.assertNotIn("Hello from ART", run_result.stdout)


if __name__ == "__main__":
    unittest.main()
