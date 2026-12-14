"""Cross-check the archived startup build and original external package."""
import re
import struct
from banks import OUT
from convert import checksum
from rank import root

manifest = (OUT/'boot/audio_pcm.inc').read_text()
rows = [tuple(map(int,re.findall(r'\d+',line))) for line in manifest.splitlines() if line.strip()]
package = (OUT/'sf64.pcm').read_bytes()
magic,count,digest = struct.unpack_from('<3I',package)
directory = package[12:12+count*16]
assert magic==0x314d4350 and count==len(rows) and checksum(directory)==digest
pool = package[12+count*16:]
linear = (OUT/'all.pcm').read_bytes()
chunks = {k:linear[a:a+2*n] for k,a,_,n in (map(int,l.split()) for l in (OUT/'offsets.txt').read_text().splitlines())}
pos = 0
for row,(offset,end,size,h) in zip(rows,struct.iter_unpack('<4I',directory)):
    data = pool[pos:pos+size]
    assert (offset,end)==row[:2] and size==((end+15)//16+1)*32
    assert data==chunks[offset] and checksum(data)==h and data[:32]==bytes(32)
    pos += size
meta = dict(l.split('=',1) for l in (root.parent/'pcm-startup/B/frame-pacing.done').read_text().splitlines())
assert pos==len(pool)==int(meta['asset_bytes']) and checksum(pool)==int(meta['asset_hash'],16)
print(count,'entries',pos,'bytes',meta['asset_hash'],'matched archived IDs, history, padded frames and Go checksum')
