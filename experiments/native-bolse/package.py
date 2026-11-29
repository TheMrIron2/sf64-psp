"""Package the diagnostic with the Fast GU settings and its audio helper."""
from pathlib import Path
import struct
import zipfile

root = Path('build/experiments/native-bolse')
boot = root / 'bench/EBOOT.PBP'
data = boot.read_bytes()
magic, version, *offsets = struct.unpack_from('<4s9I', data)
if magic != b'\0PBP' or data[offsets[6]:offsets[7]] != (root/'bench/starfox64.psp.prx').read_bytes():
    raise ValueError('packaged executable differs from the PSPLink payload')
with zipfile.ZipFile(root/'native-bolse-psp.zip','w',zipfile.ZIP_DEFLATED) as package:
    prefix = 'PSP/GAME/SF64-Bolse/'
    package.write(boot,prefix+'EBOOT.PBP')
    package.write('build/psp/unified/kcall.prx',prefix+'kcall.prx')
    package.writestr(prefix+'sf64-settings.cfg','version=2\ngraphics_backend=gu\ngraphics_quality=fast\n')
