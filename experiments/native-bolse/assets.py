"""Bake the seeded Bolse world into GE triangle streams and swizzled materials."""
from pathlib import Path
from functools import cache
import math
import re
import struct
import sys

corneria = '--corneria' in sys.argv
OUT = Path('build/experiments/native-bolse') / ('manual-gen' if corneria else 'gen')
OUT.mkdir(parents=True, exist_ok=True)
ROOT = Path('src/assets')
names = set(Path(__file__).with_name('models.txt').read_text().split())
corneria_models = set(Path(__file__).with_name('corneria-packets.txt').read_text().split()) if corneria else set()
extra_models = {}
if corneria:
    for line in Path(__file__).with_name('corneria-extra.txt').read_text().splitlines():
        model, *flags = line.split()
        if flags not in ([], ['coverage']):
            raise ValueError((model, flags))
        extra_models[model] = bool(flags)
corneria_models.update(extra_models)
names |= corneria_models
arrays, lists, groups = {}, {}, {}
for source in sorted(ROOT.glob('*/*.c')):
    if source.stem != source.parent.name:
        continue
    data = source.read_text()
    for name, body in re.findall(r'Gfx (\w+)\[\] = \{\s*(.*?)\n\};', data, re.S):
        if name in names:
            lists[name], groups[name] = body, source.parent
    if not any(path == source.parent for path in groups.values()):
        continue
    for name, body in re.findall(r'Vtx (\w+)\[\] = \{\s*(.*?)\n\};', data, re.S):
        arrays[name] = [tuple(map(int, re.findall(r'-?\d+', line))) for line in body.splitlines() if '{{{' in line]
if names != lists.keys():
    raise ValueError(names - lists.keys())

blob, header = bytearray(), []
def store(data):
    blob.extend(bytes(-len(blob) % 16))
    offset = len(blob)
    blob.extend(data)
    return offset

textures, materials, spans, models = {}, [], [], []
@cache
def pixel_file(group, name, fmt=None):
    pattern = f'{name}.{fmt or "*"}' + '.inc.c'
    local = list(group.glob(pattern))
    matches = local or list(ROOT.glob(f'*/{pattern}'))
    path, = matches
    return path

def read_pixels(path):
    return [int(v, 16) for v in re.findall(r'0x[\da-fA-F]+', path.read_text())]

def transfer(value, maximum):
    linear = value * 255 // maximum
    encoded = math.isqrt(linear * 255)
    return (encoded * maximum + 127) // 255

def rgba8888(r, g, b, a):
    return r | (g << 8) | (b << 16) | (a << 24)

def coverage_pixels(pix, w, h, fmt):
    if fmt == 'rgba16':
        opaque = [p for p in pix[:w*h] if p & 1]
        dark = all(max(p >> 11, (p >> 6) & 31, (p >> 1) & 31) <= 2 for p in opaque)
        if dark and 0 < len(opaque) < w*h:
            weights = (1, 2, 1)
            def alpha(x, y):
                total = sum(
                    255 * wx * wy * (pix[min(h-1, max(0, y+dy)) * w + min(w-1, max(0, x+dx))] & 1)
                    for dy, wy in zip((-1, 0, 1), weights) for dx, wx in zip((-1, 0, 1), weights)
                )
                return (total + 8) // 16
            return [rgba8888(0, 0, 0, alpha(x, y)) for y in range(h) for x in range(w)], 'GU_PSM_8888'
        lut = [transfer(i, 31) for i in range(32)]
        return [lut[v>>11] | (lut[(v>>6)&31]<<5) | (lut[(v>>1)&31]<<10) | 0x8000 if v & 1 else 0
                for v in pix], 'GU_PSM_5551'
    if fmt == 'rgba32':
        def premultiply(v, shift, a):
            rgb = transfer((v >> shift) & 255, 255)
            return (rgb * a + 127) // 255
        return [rgba8888(*(premultiply(v, shift, v & 255) for shift in (24, 16, 8)), v & 255)
                for v in pix], 'GU_PSM_8888'
    if fmt == 'ia16':
        def decode(v):
            intensity = transfer(v >> 8, 255)
            alpha = max(0, ((v & 255) - 32) * 255 + 111) // 223
            return rgba8888(intensity, intensity, intensity, alpha)
        return [decode(v) for v in pix], 'GU_PSM_8888'
    raise ValueError(fmt)

def texture(group, name, w, h, wrap, palette, scroll=0, coverage=False):
    key = (name, w, h, wrap, palette, scroll, coverage)
    if key in textures:
        return textures[key]
    path = pixel_file(group, name)
    fmt = path.name.split('.')[1]
    pix = read_pixels(path)
    if fmt in ('ci4', 'ci8'):
        lut = read_pixels(pixel_file(group, palette, 'tlut'))
        if fmt == 'ci4':
            pix = [index for value in pix for index in (value >> 4, value & 15)]
        pix = [lut[v] for v in pix]
    if w*h > len(pix):
        raise ValueError((name,w,h,len(pix)))
    if coverage:
        pix, psm = coverage_pixels(pix, w, h, fmt)
    elif fmt in ('rgba16', 'ci4', 'ci8'):
        lut = [transfer(i, 31) for i in range(32)]
        pix = [lut[v>>11] | (lut[(v>>6)&31]<<5) | (lut[(v>>1)&31]<<10) | ((v&1)<<15) for v in pix]
        psm = 'GU_PSM_5551'
    elif fmt == 'ia8':
        pix = [transfer(v>>4, 15)*0x111 + ((v&15)<<12) for v in pix]
        psm = 'GU_PSM_4444'
    else:
        raise ValueError((name, fmt))
    dims = [max(8, n * (2 if mode.startswith('G_TX_MIRROR') else 1)) for n, mode in zip((w,h),wrap)]
    def address(x, n, mode):
        if 'CLAMP' in mode:
            return min(x,n-1)
        if mode.startswith('G_TX_MIRROR') and (x//n)&1:
            return n-1-x%n
        return x%n
    width,height = dims
    block = 4 if psm == 'GU_PSM_8888' else 8
    texels = [pix[((address(y,h,wrap[1])+scroll)%h)*w+address(x,w,wrap[0])]
              for by in range(0,height,8) for bx in range(0,width,block)
              for y in range(by,by+8) for x in range(bx,bx+block)]
    code = 'I' if block == 4 else 'H'
    offset=store(struct.pack(f'<{len(texels)}{code}',*texels))
    idx=len(materials)
    alpha = {'rgba16': 'WORLD_ALPHA_RGBA16', 'rgba32': 'WORLD_ALPHA_RGBA32', 'ia16': 'WORLD_ALPHA_IA16'}
    materials.append((offset, width, height, psm, int('CLAMP' in wrap[0]), int('CLAMP' in wrap[1]),
                      alpha[fmt] if coverage else 'WORLD_ALPHA_DEFAULT'))
    textures[key]=idx
    return idx

def rows(data):
    return ',\n'.join('    {'+', '.join(map(str,row))+'}' for row in data)

repeat=('G_TX_WRAP','G_TX_WRAP')
ground=[texture(ROOT/'ast_bolse',f'aBoGroundTex{i}',32,32,repeat,None) for i in (1,2)]
arcmap=[]
corneria_rows = []
corneria_vertices = set()
for name, body in sorted(lists.items()):
    group=groups[name]
    image, palette=None,None
    w=h=0
    wrap=repeat
    slots={}
    final_slots = {}
    batches=[]
    strict = name in corneria_models
    coverage = extra_models.get(name, False)
    formats = {('G_IM_FMT_RGBA', 'G_IM_SIZ_16b'): 'rgba16'}
    if coverage:
        formats.update({('G_IM_FMT_RGBA', 'G_IM_SIZ_32b'): 'rgba32', ('G_IM_FMT_IA', 'G_IM_SIZ_16b'): 'ia16'})
    image_format = tile_format = None
    command_index = 0
    image_index = tile_index = size_index = -1
    render_tile = re.compile(r'G_TX_(?:NO)?MIRROR \| G_TX_(?:WRAP|CLAMP)')
    for cmd,args in re.findall(r'gs(\w+)\(([^\n]*)\)',body):
        fields=[s.strip() for s in args.split(',')]
        if cmd in ('DPLoadTextureBlock', 'DPLoadTextureBlock_4b'):
            image=fields[0]
            dim = 2 if cmd.endswith('_4b') else 3
            w,h=map(int,fields[dim:dim+2])
            wrap=tuple(fields[dim+3:dim+5])
            if strict:
                image_format = tile_format = tuple(fields[1:3])
                if (image_format not in formats or fields[5] != '0' or
                        fields[8:10] != [str(w.bit_length()-1), str(h.bit_length()-1)] or
                        fields[10:] != ['G_TX_NOLOD'] * 2):
                    raise ValueError((name, cmd, fields))
                image_index, tile_index, size_index = command_index, command_index + 5, command_index + 6
        elif cmd=='DPSetTextureImage':
            image=fields[-1]
            image_format = tuple(fields[:2])
            if strict and (image_format not in formats or fields[2] != '1'):
                raise ValueError((name, cmd, fields))
            image_index = command_index
        elif cmd=='DPLoadTLUT_pal256':
            palette=fields[0]
        elif cmd=='DPLoadTLUT_pal16':
            if fields[0] != '0':
                raise ValueError((name, cmd, fields))
            palette=fields[1]
        elif cmd=='DPSetTileSize':
            w,h=(1+int(v,0)//4 for v in fields[-2:])
            if strict and (fields[0] != 'G_TX_RENDERTILE' or any(int(v,0) for v in fields[1:3])):
                raise ValueError((name, cmd, fields))
            size_index = command_index
        elif cmd=='DPSetTile' and fields[4]=='G_TX_RENDERTILE':
            wrap=(fields[9], fields[6])
            tile_format = tuple(fields[:2])
            if strict and (tile_format not in formats or int(fields[3],0) or
                           fields[5] != '0' or fields[8] != 'G_TX_NOLOD' or fields[11] != 'G_TX_NOLOD'):
                raise ValueError((name, cmd, fields))
            tile_index = command_index
        elif cmd=='SPVertex':
            target,count,slot=fields
            sym,off=re.fullmatch(r'&?(\w+)(?:\[(\d+)\])?',target).groups()
            for i in range(int(count)):
                idx=int(off or 0)+i
                v=arrays[sym][idx]
                if len(v)!=10: raise ValueError((sym,idx,v))
                slots[int(slot)+i]=(v,idx)
                final_slots[int(slot)+i] = (sym, idx)
        elif cmd in ('SP1Triangle','SP2Triangles'):
            if strict and (min(image_index,tile_index,size_index) < 0 or
                           min(w,h) < 8 or (w & (w-1)) or (h & (h-1)) or
                           any(not render_tile.fullmatch(mode) for mode in wrap) or
                           image_format != tile_format or
                           pixel_file(group, image).name.split('.')[1] != formats[image_format]):
                raise ValueError((name, 'nonlocal or unsupported texture', image, w, h, wrap))
            mat=texture(group,image,w,h,wrap,palette,coverage=coverage) if image else -1
            if not batches or batches[-1][0] != mat:
                batches.append((mat, []))
            batches[-1][1].extend(slots[int(v)] for i,v in enumerate(fields) if i%4!=3)
        elif cmd not in {'DPSetTile','DPTileSync','DPLoadSync','DPPipeSync','DPLoadBlock','SPTexture','DPSetTextureLUT',
                         'SPEndDisplayList','SPClearGeometryMode','SPSetGeometryMode'}:
            raise ValueError((name,cmd))
        if strict:
            if cmd not in {'DPLoadTextureBlock','DPSetTextureImage','DPSetTile','DPSetTileSize','DPTileSync',
                           'DPLoadSync','DPPipeSync','DPLoadBlock','SPVertex','SP1Triangle','SP2Triangles',
                           'SPEndDisplayList'}:
                raise ValueError((name, cmd))
            if cmd == 'DPLoadBlock' and (fields[0] != 'G_TX_LOADTILE' or any(int(v,0) for v in fields[1:3])):
                raise ValueError((name, cmd, fields))
            command_index += 7 if cmd == 'DPLoadTextureBlock' else 1
    if name=='aBoGroundTileDL':
        # Partition the four thousand unit tile before GE clipping
        batches.clear()
        batches.append((-1, []))
        n=8
        def tile(i,j):
            return ((400-800*i/n,0,-400+800*j/n,0,3058*(1-i/n),-2034+3057*j/n,0,127,0,255),0)
        for j in range(n):
            for i in range(n):
                a,b,c,d=tile(i,j),tile(i+1,j),tile(i+1,j+1),tile(i,j+1)
                batches[-1][1].extend((b,c,d,b,d,a))
    first=len(spans)
    for mat,stream in batches:
        def vertex(v):
            x,y,z,_,u,t,nx,ny,nz,_=v
            return struct.pack('<ffBBBx3f',u/32,t/32,nx&255,ny&255,nz&255,x,y,z)
        verts={}
        indices=[]
        for v,idx in stream:
            key=(vertex(v),idx if name=='aBoBaseElectricArcDL' else None)
            if key not in verts:
                verts[key]=len(verts)
                if name=='aBoBaseElectricArcDL': arcmap.append(idx)
            indices.append(verts[key])
        vo=store(b''.join(data for data,_ in verts))
        io=store(struct.pack(f'<{len(indices)}H',*indices))
        spans.append((vo,io,mat,len(indices),len(verts)))
    models.append((name,first,len(spans)-first))
    if strict:
        vertices = [v for _, stream in batches for v, _ in stream]
        if not vertices or any(not any(v[6:9]) for v in vertices) or max(final_slots) >= 32:
            raise ValueError((name, 'Corneria vertex format'))
        bounds = [[fn(v[axis] for v in vertices) for axis in range(3)] for fn in (min,max)]
        center = [(lo + hi) * 0.5 for lo, hi in zip(*bounds)]
        extent = [(hi - lo) * 0.5 + 1 for lo, hi in zip(*bounds)]
        vectors = ', '.join('{' + ', '.join(map(str, v)) + '}' for v in (center, extent))
        outputs = []
        for slot, (sym, index) in sorted(final_slots.items()):
            corneria_vertices.add(sym)
            outputs.append(f'[{slot}] = &{sym}[{index}]')
        mask = sum(1 << slot for slot in final_slots)
        corneria_rows.append(f'    [MODEL_{name}] = {{ 0x{mask:08x}U, {image_index}, {tile_index}, {size_index}, '
                            f'{vectors}, {{{", ".join(outputs)}}}, '
                            f'{int(name in extra_models)}, {int(coverage)} }},')

shield_key, = (key for key in textures if key[0] == 'aBoBaseShieldTex')
shield = [texture(ROOT/'ast_bolse',*shield_key[:-2],scroll=phase*2) for phase in range(8)]
header.append('static const unsigned sShieldMaterials[] = {'+', '.join(map(str,shield))+'};')
header.extend([f'extern Gfx {name}[];' for name,_,_ in models])
header.append('enum { '+', '.join('MODEL_'+n for n,_,_ in models)+', MODEL_COUNT };')
header.append('static const WorldTexture sTextures[] = {\n'+rows(materials)+'\n};')
header.append('static const WorldSpan sSpans[] = {\n'+rows(spans)+'\n};')
header.append('static const WorldModel sModels[] = {\n'+rows(models)+'\n};')
header.append('static const u8 sArcMap[] = {'+', '.join(map(str,arcmap))+'};')
header.append('static const unsigned sGroundMaterials[] = {'+', '.join(map(str,ground))+'};')
if corneria_models:
    header.extend(f'extern Vtx {name}[];' for name in sorted(corneria_vertices))
    header.append('static const WorldMeshInfo sWorldMeshInfo[MODEL_COUNT] = {\n' +
                  '\n'.join(corneria_rows) + '\n};')
(OUT/'geometry.inc.c').write_text('\n'.join(header)+'\n')
(OUT/'geometry.bin').write_bytes(blob)
print(f'{len(models)} models, {len(spans)} spans, {len(materials)} textures, {len(blob)} bytes, '
      f'{sum(t[1]*t[2]*(4 if t[3] == "GU_PSM_8888" else 2) for t in materials)} texture bytes')
