import struct
from pathlib import Path

out = Path('build/experiments/native-bolse/gen')
out.mkdir(parents=True, exist_ok=True)
indices = []
vertex_bytes, fallback_bytes = bytearray(), bytearray()

def point(x, z):
    u = 20947 * (x + 4000) / 8000
    t = (-19923 + (z + 6000) * 10474 / 6000 if z <= 0
         else -9449 + z * 10472 / 6000)
    return u, t

for zcell in range(16):
    z0, z1 = -6000 + zcell * 750, -6000 + (zcell + 1) * 750
    for x, z in ((-4000,z0),(4000,z0),(-4000,z1),(4000,z1)):
        u, t = point(x, z)
        fallback_bytes.extend(struct.pack('<hhhHhh4B', x, 0, z, 0, round(u), round(t), 0, 120, 0, 255))
    for xcell in range(16):
        x0, x1 = -4000 + xcell * 500, -4000 + (xcell + 1) * 500
        first = len(vertex_bytes) // 28
        for x, z in ((x0,z0),(x1,z0),(x0,z1),(x1,z1)):
            u, t = point(x, z)
            vertex_bytes.extend(struct.pack('<ffI4B3f', u, t, 0xffffffff, 0, 120, 0, 0, x, 0, z))
        indices.extend(first+i for i in (0,2,3,0,3,1))

for name, data in [('vertices', vertex_bytes), ('indices', struct.pack(f'<{len(indices)}H', *indices)),
                   ('fallback', fallback_bytes)]:
    (out/f'ground-{name}.bin').write_bytes(data)
