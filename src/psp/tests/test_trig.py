"""Compare the game's sine and cosine with the host's double results"""

from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
FLAGS = ["-O2", "-w", "-std=gnu99", "-fno-builtin", "-ffp-contract=off", "-DTARGET_PSP=1", "-D_LANGUAGE_C",
         "-D_MIPS_SZLONG=32", "-DF3DEX_GBI", "-DVERSION_US=1", "-Iinclude", "-Ilib/ultralib/include",
         "-Ilib/ultralib/include/PR", "-I."]
CHECK = r"""
#include <math.h>
#include <stdio.h>
float game_sin(float);
float game_cos(float);
int main(void) {
    static const double limits[] = { 7.0, 8192.0, 1048576.0, 3.0e6 };
    for (int range = 0; range < 4; range++) {
        double worst = 0.0;
        for (int i = 0; i <= 1000000; i++) {
            float x = (float) (limits[range] * (i / 500000.0 - 1.0));
            double sine = fabs(game_sin(x) - sin((double) x));
            double cosine = fabs(game_cos(x) - cos((double) x));
            if (fabsf(x) > 8192.0f && fabsf(x) <= 1048576.0f) {
                // allow one step of the input
                double spacing = nextafterf(fabsf(x), INFINITY) - fabsf(x);
                sine -= spacing;
                cosine -= spacing;
            }
            if (!(sine <= worst)) worst = sine;
            if (!(cosine <= worst)) worst = cosine;
        }
        printf("%g\n", worst);
    }
    return 0;
}
"""


@unittest.skipUnless(shutil.which("gcc") and shutil.which("objcopy"), "needs gcc and objcopy")
class TrigTest(unittest.TestCase):
    def test_error(self):
        with tempfile.TemporaryDirectory() as folder:
            folder = Path(folder)
            objects = []
            for name, weak in (("sin", "fsin"), ("cos", "fcos")):
                target = folder / f"{name}.o"
                subprocess.run(["gcc", *FLAGS, "-c", f"src/libultra/gu/{name}f.c", "-o", target], cwd=ROOT, check=True)
                # the weak names would replace the host's own functions
                subprocess.run(["objcopy", "--redefine-sym", f"__{name}f=game_{name}", f"--strip-symbol={name}f",
                                f"--strip-symbol={weak}", target], check=True)
                objects.append(target)
            (folder / "check.c").write_text(CHECK)
            subprocess.run(["gcc", "-O2", folder / "check.c", *objects, "-lm", "-o", folder / "check"], check=True)
            output = subprocess.run([folder / "check"], check=True, capture_output=True, text=True).stdout
        self.assertEqual(len(output.split()), 4)
        for worst in map(float, output.split()):
            self.assertLess(worst, 2.0e-6)


if __name__ == "__main__":
    unittest.main()
