"""Compare random display lists before and after the tidy pass"""

from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
FLAGS = ["-O2", "-w", "-std=c99", "-D_POSIX_C_SOURCE=200809L", "-no-pie", "-DTARGET_PSP=1", "-D_LANGUAGE_C",
         "-DLANGUAGE_C", "-D_MIPS_SZLONG=32", "-DF3DEX_GBI", "-DVERSION_US=1", "-Iinclude", "-Ilib/n64psp/include",
         "-Ilib/ultralib/include", "-Ilib/ultralib/include/PR", "-I."]
SOURCES = ["src/psp/tests/dl_tidy_test.c", "src/psp/dl_tidy.c", "src/engine/fox_rcp_setup.c"]


@unittest.skipUnless(shutil.which("gcc"), "needs gcc")
class TidyTest(unittest.TestCase):
    def test_same_drawing(self):
        with tempfile.TemporaryDirectory() as folder:
            program = Path(folder) / "tidy"
            subprocess.run(["gcc", *FLAGS, *SOURCES, "-o", program], cwd=ROOT, check=True)
            result = subprocess.run([program], capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()
