"""Package the manual GU build with its audio helper."""
from pathlib import Path
import zipfile

root = Path("build/experiments/native-bolse")
with zipfile.ZipFile(root / "native-bolse-manual.zip", "w", zipfile.ZIP_DEFLATED) as package:
    prefix = "PSP/GAME/SF64-Bolse/"
    package.write(root / "manual/EBOOT.PBP", prefix + "EBOOT.PBP")
    package.write("build/psp/unified/kcall.prx", prefix + "kcall.prx")
    package.writestr(prefix + "sf64-settings.cfg", "version=2\ngraphics_backend=gu\ngraphics_quality=fast\n")
