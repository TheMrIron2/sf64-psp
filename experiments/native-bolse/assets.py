"""Inventory and bake extracted US display lists for the ordered GU renderer."""
import argparse
from collections import Counter
from functools import cache
import json
import math
from pathlib import Path
import re
import struct

from world_inventory import AssetRejected, extract_assets, source_risks

HERE = Path(__file__).parent
ROOT = Path('src/assets')
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--corneria', action='store_true')
parser.add_argument('--inventory', type=Path)
parser.add_argument('--inventory-only', action='store_true')
parser.add_argument('--auto-group', action='append', default=[])
parser.add_argument('--selection', type=Path, action='append', default=[])
parser.add_argument('--budget-kib', type=int)
parser.add_argument('--residency', action='store_true')
args = parser.parse_args()
if args.residency and args.budget_kib is not None:
    parser.error('--budget-kib applies to the legacy static compiler only')
if args.budget_kib is None:
    args.budget_kib = 192
if args.budget_kib < 0 or (args.inventory_only and not args.inventory):
    parser.error('use a nonnegative budget and supply --inventory with --inventory-only')
if (args.auto_group or args.selection) and not args.corneria:
    parser.error('automatic selection currently plugs into the Corneria ordered renderer')

if args.residency and not (args.corneria and args.inventory and not args.inventory_only):
    parser.error('--residency requires --corneria and --inventory')

OUT = Path('build/experiments/native-bolse') / ('manual-gen' if args.corneria else 'gen')
names = set((HERE/'models.txt').read_text().split())
corneria_models = set((HERE/'corneria-packets.txt').read_text().split()) if args.corneria else set()
extra_models = {}
if args.corneria:
    for line in (HERE/'corneria-extra.txt').read_text().splitlines():
        model, *flags = line.split()
        if flags not in ([], ['coverage']):
            raise ValueError((model, flags))
        extra_models[model] = bool(flags)
shared_models = dict(line.split() for line in (HERE/'shared-materials.txt').read_text().splitlines()) if args.corneria else {}
texture_models = dict(line.split() for line in (HERE/'texture-models.txt').read_text().splitlines()) if args.corneria else {}
if set(texture_models.values()) - {'opaque', 'coverage', 'inherited'}:
    raise ValueError('unsupported texture model variant')
audited_models = ['aAwSlippyHeadDL', 'aAwFalcoHeadDL', 'aAwPeppyHeadDL', 'aAwFoxHeadDL',
                  *(f'aCoGarugaDebris{i}DL' for i in (7, 10, 3, 1, 6, 2, 4, 5, 8, 9))] if args.corneria else []
texture_models.update(dict.fromkeys(audited_models, 'opaque'))
clip_models = set((HERE/'clip-models.txt').read_text().split()) if args.corneria else set()
corneria_models.update(extra_models)
names |= corneria_models
lists, arrays, sources = extract_assets(ROOT)
auto_groups = set(args.auto_group)
policy_variants = {}
all_variant_groups = set()
deferred_assets = {}
ordered_reuse = set()
particle_models = set()
if args.residency:
    from residency import POLICY
    for mission in POLICY['missions'].values():
        auto_groups.update(mission.get('auto_groups', ()))
        policy_variants.update(mission.get('variants', {}))
        if mission.get('all_variants'):
            all_variant_groups.update(mission.get('auto_groups', ()))
        deferred_assets.update(mission.get('defer_assets', {}))
        ordered_reuse.update(mission.get('ordered_reuse', ()))
        particle_models.update(mission.get('particle_models', ()))
        clip_models.update(mission.get('clip_models', ()))
        clip_groups = set(mission.get('clip_groups', ()))
        clip_models.update(name for name in lists if sources[name].parent.name in clip_groups)

if not args.inventory_only and names - lists.keys():
    raise ValueError(f'missing reviewed assets {sorted(names - lists.keys())}')

blob, header = bytearray(), []
baked_offsets = {}
unpacked_bytes = 0
deduplicate = args.residency or (args.corneria and args.budget_kib > 0 and bool(args.selection or args.auto_group))
data_sizes = {}

def over_budget(size):
    return not args.residency and size > args.budget_kib * 1024

def store(data):
    global unpacked_bytes
    unpacked_bytes = ((unpacked_bytes + 15) & ~15) + len(data)
    previous = baked_offsets.get(data)
    if previous is not None:
        return previous
    blob.extend(bytes(-len(blob) % 16))
    offset = len(blob)
    blob.extend(data)
    data_sizes[offset] = len(data)
    if deduplicate:
        baked_offsets[data] = offset
    return offset

textures, materials, spans, models = {}, [], [], []
scroll_slots, scroll_materials = {}, {}
texture_banks = {}
texture_bank_parts = {}
cached_materials = {}
clip_sections = {}
span_texture_scales = {}
model_local_texgen = set()
ground_quads = []
@cache
def pixel_file(group, name, fmt=None):
    pattern = f'{name}.{fmt or "*"}' + '.inc.c'
    local = list(group.glob(pattern))
    matches = local or list(ROOT.glob(f'*/{pattern}'))
    if len(matches) != 1:
        raise AssetRejected('texture-dependency', f'{name} resolved to {len(matches)} pixel files')
    return matches[0]

@cache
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

def texture(group, name, w, h, wrap, palette, scroll=0, coverage=False, soft_ia8=False):
    key = (name, w, h, wrap, palette, scroll, coverage, soft_ia8)
    if key in textures:
        return textures[key]
    path = pixel_file(group, name)
    fmt = path.name.split('.')[1]
    pix = texture_banks.get((name, w, h)) or read_pixels(path)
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
    elif soft_ia8 and fmt == 'ia8':
        pix = [rgba8888(*([transfer((v >> 4) * 17, 255)] * 3),
                        (v & 15) * 17 if soft_ia8 == 'raw' else
                        max(0, ((v & 15) * 17 - 32) * 255 + 111) // 223) for v in pix]
        psm = 'GU_PSM_8888'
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
arcmap=[]
corneria_rows = []
mesh_records = []
alternates = {}
corneria_vertices = set()
corneria_palettes = set()

def decode(name, strict, coverage, automatic=False, risks=None, shared=None, scrolls=None, geometry_only=False,
           inherited=False, live=None):
    commands = lists[name]
    group = sources[name].parent
    dependencies = set()
    tile_masks = None
    image_loaded = False
    load_format = None
    image, palette=None,None
    w=h=0
    wrap=repeat
    slots={}
    final_slots = {}
    batches=[]
    scales = []
    local_scale = 0
    linear_gen = False
    generated_slots = set()
    final_binding = None
    formats = {('G_IM_FMT_RGBA', 'G_IM_SIZ_16b'): 'rgba16'}
    if coverage:
        formats.update({('G_IM_FMT_RGBA', 'G_IM_SIZ_32b'): 'rgba32', ('G_IM_FMT_IA', 'G_IM_SIZ_16b'): 'ia16'})
    if shared in ('GLOW', 'SHADOW'):
        formats = {('G_IM_FMT_IA', 'G_IM_SIZ_8b'): 'ia8'}
    if shared == 'PARTICLE':
        formats = {('G_IM_FMT_IA', 'G_IM_SIZ_8b'): 'ia8'}
    if shared == 'PALETTE':
        formats.update({('G_IM_FMT_CI', 'G_IM_SIZ_4b'): 'ci4', ('G_IM_FMT_CI', 'G_IM_SIZ_8b'): 'ci8'})
    palette_size, lut_enabled = 0, False
    image_format = tile_format = None
    command_index = 0
    image_index = tile_index = size_index = -1
    render_tile = re.compile(r'G_TX_(?:NO)?MIRROR \| G_TX_(?:WRAP|CLAMP)')
    render_line = None
    if automatic and name in risks:
        raise risks[name]
    for command_index_in_source, (cmd, fields) in enumerate(commands):
        if cmd == 'SPEndDisplayList' and command_index_in_source != len(commands) - 1:
            raise AssetRejected('unsupported-command', 'commands after end-of-list')
        palette_command = shared == 'PALETTE' and cmd in {
            'DPLoadTextureBlock_4b', 'DPSetTextureLUT', 'DPLoadTLUT_pal16', 'DPLoadTLUT_pal256'
        }
        local_state = shared == 'PALETTE' and cmd in {'SPTexture', 'SPSetGeometryMode', 'SPClearGeometryMode'}
        lut_reset = cmd == 'DPSetTextureLUT' and fields == ['G_TT_NONE']
        texture_only = geometry_only and cmd in {
            'DPLoadTextureBlock_4b', 'DPSetTextureLUT', 'DPLoadTLUT_pal16', 'DPLoadTLUT_pal256',
            'DPLoadTile', 'SPTexture'
        }
        if strict and not (palette_command or texture_only or local_state or lut_reset) and cmd not in {'DPLoadTextureBlock','DPSetTextureImage','DPSetTile','DPSetTileSize','DPTileSync',
                                  'DPLoadSync','DPPipeSync','DPLoadBlock','SPVertex','SP1Triangle','SP2Triangles',
                                  'SPEndDisplayList'}:
            reason = ('material-semantics' if cmd.startswith(('DPSet', 'DPLoadTLUT', 'SPTexture', 'SPSetGeometry',
                                                               'SPClearGeometry'))
                      else 'nested-display-list' if cmd in ('SPDisplayList', 'SPBranchList')
                      else 'unsupported-command')
            raise AssetRejected(reason, cmd)
        if (geometry_only or inherited) and cmd not in ('SPVertex', 'SP1Triangle', 'SP2Triangles', 'SPEndDisplayList'):
            if inherited and cmd not in ('DPTileSync', 'DPLoadSync', 'DPPipeSync'):
                raise AssetRejected('texture-dependency', 'inherited mesh must leave incoming texture state intact')
            continue
        if local_state:
            if cmd == 'SPTexture' and fields[2:] == ['0', 'G_TX_RENDERTILE', 'G_ON']:
                s, t = (int(value, 0) for value in fields[:2])
                if 0 < s <= 0xffff and 0 < t <= 0xffff:
                    local_scale = 0 if s == t == 0xffff else (s << 16) | t
                else:
                    raise AssetRejected('material-semantics', 'unsupported local texture scale')
            elif cmd != 'SPTexture' and fields == ['G_TEXTURE_GEN | G_TEXTURE_GEN_LINEAR']:
                linear_gen = cmd == 'SPSetGeometryMode'
            else:
                raise AssetRejected('material-semantics', 'unsupported local ' + cmd)
        elif cmd in ('DPLoadTextureBlock', 'DPLoadTextureBlock_4b'):
            image=fields[0]
            image_loaded = True
            dim = 2 if cmd.endswith('_4b') else 3
            w,h=map(int,fields[dim:dim+2])
            wrap=tuple(fields[dim+3:dim+5])
            if strict:
                image_format = tile_format = ('G_IM_FMT_CI', 'G_IM_SIZ_4b') if dim == 2 else tuple(fields[1:3])
                tile_masks = fields[dim+5:dim+7]
                if ((dim == 2 and fields[1] != 'G_IM_FMT_CI') or image_format not in formats or
                        fields[dim+2] != '0' or fields[dim+7:] != ['G_TX_NOLOD'] * 2):
                    raise AssetRejected('material-semantics', f'{cmd} format, palette or LOD')
                if tile_masks != [str(w.bit_length()-1), str(h.bit_length()-1)]:
                    raise AssetRejected('material-semantics', f'{cmd} wrap mask')
                image_index, tile_index, size_index = command_index, command_index + 5, command_index + 6
                render_line = None
        elif cmd=='DPSetTextureImage':
            image=fields[-1]
            image_loaded = False
            image_format = tuple(fields[:2])
            if strict and (image_format not in formats or fields[2] != '1'):
                raise AssetRejected('material-semantics', f'{cmd} format or stride')
            image_index = command_index
        elif cmd == 'DPSetTextureLUT' and shared == 'PALETTE':
            if fields[0] not in ('G_TT_RGBA16', 'G_TT_NONE'):
                raise AssetRejected('material-semantics', 'unsupported palette encoding')
            lut_enabled = fields[0] == 'G_TT_RGBA16'
        elif cmd=='DPLoadTLUT_pal256':
            palette=fields[0]
            palette_size = 256
        elif cmd=='DPLoadTLUT_pal16':
            if fields[0] != '0':
                raise ValueError((name, cmd, fields))
            palette=fields[1]
            palette_size = 16
        elif cmd=='DPSetTileSize':
            w,h=(1+int(v,0)//4 for v in fields[-2:])
            if strict and (fields[0] != 'G_TX_RENDERTILE' or any(int(v,0) for v in fields[1:3])):
                raise AssetRejected('material-semantics', 'tile-size origin or render tile')
            size_index = command_index
        elif cmd=='DPSetTile' and fields[4]=='G_TX_RENDERTILE':
            wrap=(fields[9], fields[6])
            tile_format = tuple(fields[:2])
            tile_masks = [fields[10], fields[7]]
            render_line = int(fields[2], 0)
            if strict and (tile_format not in formats or int(fields[3],0) or
                           fields[5] != '0' or fields[8] != 'G_TX_NOLOD' or fields[11] != 'G_TX_NOLOD'):
                raise AssetRejected('material-semantics', 'render tile format, palette, TMEM or LOD')
            tile_index = command_index
        elif cmd == 'DPLoadBlock':
            if strict and (fields[0] != 'G_TX_LOADTILE' or any(int(v,0) for v in fields[1:3])):
                raise AssetRejected('texture-dependency', 'nonstandard load block')
            if automatic and (image is None or load_format != image_format):
                raise AssetRejected('texture-dependency', 'load block requires a local image and load tile')
            if automatic and int(fields[3], 0) + 1 != w * h:
                raise AssetRejected('texture-dependency', 'load block extent differs from render tile size')
            if automatic:
                line = w // {'G_IM_SIZ_8b': 8, 'G_IM_SIZ_16b': 4, 'G_IM_SIZ_32b': 2}[image_format[1]]
                if not line or int(fields[4], 0) != (2048 + line - 1) // line:
                    raise AssetRejected('texture-dependency', 'load block has a nonstandard row stride')
            image_loaded = True
        elif cmd == 'DPSetTile' and automatic:
            if (fields[4] != 'G_TX_LOADTILE' or int(fields[2], 0) or int(fields[3], 0) or
                    tuple(fields[:2]) != image_format):
                raise AssetRejected('texture-dependency', 'unsupported load tile or TMEM address')
            load_format = tuple(fields[:2])
        elif cmd=='SPVertex':
            target,count,slot=fields
            match = re.fullmatch(r'&?(\w+)(?:\[(\d+)\])?', target)
            if not match:
                raise AssetRejected('mutable-geometry', f'nonstatic vertex source {target}')
            sym, off = match.groups()
            dependencies.add(sym)
            if sym not in arrays or arrays[sym] is None:
                raise AssetRejected('mutable-geometry', f'no extracted immutable vertices for {sym}')
            if automatic and sym in risks:
                raise risks[sym]
            if not 0 <= int(slot) < int(slot) + int(count) <= 32 and strict:
                raise AssetRejected('vertex-range', f'load into {slot} for {count} vertices')
            if int(off or 0) + int(count) > len(arrays[sym]):
                raise AssetRejected('vertex-range', f'{sym} source overrun')
            for i in range(int(count)):
                idx=int(off or 0)+i
                v=arrays[sym][idx]
                if len(v)!=10: raise ValueError((sym,idx,v))
                slots[int(slot)+i]=(v,idx)
                final_slots[int(slot)+i] = (sym, idx)
                if linear_gen:
                    generated_slots.add(int(slot)+i)
                else:
                    generated_slots.discard(int(slot)+i)
        elif cmd in ('SP1Triangle','SP2Triangles'):
            indices = [int(v) for i, v in enumerate(fields) if i % 4 != 3]
            if any(v not in slots for v in indices):
                raise AssetRejected('inherited-vertex', 'triangle references a slot not loaded by the list')
            if shared == 'PALETTE' and (bool(local_scale) != linear_gen or
                                       any((v in generated_slots) != linear_gen for v in indices)):
                raise AssetRejected('material-semantics', 'local texture state crosses a vertex load')
            if strict and not (geometry_only or inherited):
                if min(image_index, tile_index, size_index) < 0:
                    raise AssetRejected('texture-dependency', 'triangle inherits image, render tile or dimensions')
                if not image_loaded:
                    raise AssetRejected('texture-dependency', f'{image} lacks a local load')
                if (min(w,h) < 4 or (w & (w-1)) or (h & (h-1)) or
                        any(not render_tile.fullmatch(mode) for mode in wrap)):
                    raise AssetRejected('material-semantics', 'unsupported dimensions or wrap')
                if automatic and tile_masks != [str(w.bit_length()-1), str(h.bit_length()-1)]:
                    raise AssetRejected('material-semantics', 'render tile wrap masks differ from dimensions')
                if automatic and render_line is not None and render_line != w // (8 if tile_format[1] == 'G_IM_SIZ_8b' else 4):
                    raise AssetRejected('material-semantics', 'render tile has a nonstandard row stride')
                if image_format != tile_format or pixel_file(group, image).name.split('.')[1] != formats[image_format]:
                    raise AssetRejected('material-semantics', 'image and tile pixel formats disagree')
                if shared == 'PALETTE' and image_format[0] == 'G_IM_FMT_CI':
                    expected = {'ci4': 16, 'ci8': 256}.get(formats[image_format])
                    if not lut_enabled or not expected or palette_size != expected or palette in risks:
                        if palette in risks:
                            raise risks[palette]
                        raise AssetRejected('texture-dependency', 'palette must be local and enabled')
                    pixels = read_pixels(pixel_file(group, image))
                    palette_indices = [i for v in pixels for i in (v >> 4, v & 15)] if expected == 16 else pixels
                    if max(palette_indices[:w*h], default=0) >= min(expected, len(read_pixels(pixel_file(group, palette, 'tlut')))):
                        raise AssetRejected('texture-dependency', 'texture indexes outside the extracted palette')
                    dependencies.add(palette)
                elif shared == 'PALETTE' and lut_enabled:
                    raise AssetRejected('material-semantics', 'RGBA span with TLUT enabled')
                pixels = texture_banks.get((image, w, h)) if scrolls is not None else None
                if len(pixels or read_pixels(pixel_file(group, image))) * (2 if formats[image_format] == 'ci4' else 1) < w*h:
                    raise AssetRejected('texture-dependency', f'{image} has insufficient extracted pixels')
            if image:
                dependencies.add(image)
                live_rgba = live and live.get(image) == (w, h) and image_format == ('G_IM_FMT_RGBA', 'G_IM_SIZ_16b')
                if automatic and image in risks and not live_rgba:
                    if scrolls is None or scrolls.get(image) != (w, h) or image_format != ('G_IM_FMT_RGBA', 'G_IM_SIZ_16b'):
                        raise risks[image]
                    if wrap != ('G_TX_NOMIRROR | G_TX_WRAP',) * 2:
                        raise AssetRejected('material-semantics', 'scrolling needs unmixed wrap on both axes')
                    if coverage and coverage_pixels(read_pixels(pixel_file(group, image)), w, h, 'rgba16')[1] != 'GU_PSM_5551':
                        raise AssetRejected('material-semantics', 'scrolling filtered coverage needs a wrap-aware kernel')
            material = (group, image, w, h, wrap, None if shared == 'PALETTE' and image_format[0] != 'G_IM_FMT_CI' else palette) if image else None
            if not batches or batches[-1][0] != material or scales[-1] != local_scale:
                batches.append((material, []))
                scales.append(local_scale)
            batches[-1][1].extend(slots[v] for v in indices)
            final_binding = image_index, tile_index, size_index, palette
        elif cmd not in {'DPSetTile','DPTileSync','DPLoadSync','DPPipeSync','SPTexture','DPSetTextureLUT',
                         'SPEndDisplayList','SPClearGeometryMode','SPSetGeometryMode'}:
            raise AssetRejected('unsupported-command', cmd)
        if strict:
            command_index += (7 if cmd in ('DPLoadTextureBlock', 'DPLoadTextureBlock_4b') else
                              6 if cmd in ('DPLoadTLUT_pal16', 'DPLoadTLUT_pal256') else 1)
    if strict and (not commands or commands[-1][0] != 'SPEndDisplayList'):
        raise AssetRejected('unsupported-command', 'missing end-of-list')
    if strict and not batches:
        raise AssetRejected('no-geometry', 'no self-contained triangles')
    if shared and shared != 'PALETTE' and len(batches) != 1:
        raise AssetRejected('material-semantics', 'shared material needs one local texture')
    if shared == 'PALETTE' and (not palette or local_scale or linear_gen or generated_slots or
                               final_binding != (image_index, tile_index, size_index, palette)):
        raise AssetRejected('material-semantics', 'palette list must restore incoming texture modes and vertex slots')
    if shared == 'PARTICLE' and len(batches[0][1]) != 3:
        raise AssetRejected('material-semantics', 'particle batch requires a single triangle')
    if shared == 'ARC' and any(v >> 1 for v in read_pixels(pixel_file(group, image)) if not v & 1):
        raise AssetRejected('material-semantics', 'transparent arc texels must have zero RGB')
    if automatic and not geometry_only and not coverage and shared not in ('GLOW', 'SHADOW', 'ARC', 'LASER', 'PARTICLE') and any(not any(v[6:9]) for _, stream in batches for v, _ in stream):
        raise AssetRejected('material-semantics', 'zero normal needs a vertex colour or lighting path')
    return batches, final_slots, (image_index, tile_index, size_index), dependencies, scales


def planar_ground_quads(decoded):
    batches, _, _, _, _ = decoded
    if len(batches) != 1:
        raise AssetRejected('terrain', 'plane needs one material')
    vertices = [v for v, _ in batches[0][1]]
    lo_x, hi_x = min(v[0] for v in vertices), max(v[0] for v in vertices)
    lo_z, hi_z = min(v[2] for v in vertices), max(v[2] for v in vertices)
    samples = {(v[0], v[2]): v for v in vertices}
    front = samples.get((lo_x, hi_z))
    right = samples.get((hi_x, hi_z))
    back = samples.get((lo_x, lo_z))
    if not front or not right or not back or lo_x == hi_x or lo_z == hi_z:
        raise AssetRejected('terrain', 'missing rectangle corners')

    def uv(x, z, axis):
        return (front[axis] + (right[axis] - front[axis]) * (x - lo_x) / (hi_x - lo_x) +
                (back[axis] - front[axis]) * (hi_z - z) / (hi_z - lo_z))

    twice_area = 0
    for i in range(0, len(vertices), 3):
        a, b, c = vertices[i:i+3]
        area = (b[2] - a[2]) * (c[0] - a[0]) - (b[0] - a[0]) * (c[2] - a[2])
        if area <= 0:
            raise AssetRejected('terrain', 'plane needs consistent triangle facing')
        twice_area += area
    if (twice_area != (hi_x - lo_x) * (hi_z - lo_z) * 2 or
            any(v[1] != front[1] or v[6:10] != front[6:10] or
                any(abs(uv(v[0], v[2], axis) - v[axis]) > 0.001 for axis in (4, 5)) for v in vertices)):
        raise AssetRejected('terrain', 'plane needs flat normals and affine UVs')
    mx, mz = (lo_x + hi_x) / 2, (lo_z + hi_z) / 2
    quads = []
    for left, right_x in ((lo_x, mx), (mx, hi_x)):
        for bottom, top in ((hi_z, mz), (mz, lo_z)):
            for x, z in ((left, bottom), (right_x, bottom), (right_x, top), (left, top)):
                normal = '{' + ', '.join(str(v & 255) for v in front[6:9]) + ', 0}'
                quads.append((uv(x, z, 4) / 32, uv(x, z, 5) / 32, normal, x, front[1], z))
    return quads

def emit_model(name, decoded, strict, coverage, expanded, automatic=False, alternate=False, inherited=False, cached_sources=None,
               shared=None, live=()):
    model_id = name + '__' + ('coverage' if coverage else 'opaque') if alternate else name
    batches, _, _, _, scales = decoded
    if name=='aBoGroundTileDL':
        # Partition the four thousand unit tile before GE clipping
        batches.clear()
        batches.append((None, []))
        scales = [0]
        n=8
        def tile(i,j):
            return ((400-800*i/n,0,-400+800*j/n,0,3058*(1-i/n),-2034+3057*j/n,0,127,0,255),0)
        for j in range(n):
            for i in range(n):
                a,b,c,d=tile(i,j),tile(i+1,j),tile(i+1,j+1),tile(i,j+1)
                batches[-1][1].extend((b,c,d,b,d,a))
    if name in clip_models:
        # Keep projected vertices within the shared clipping workspace
        partitioned, partition_scales = [], []
        for (material, stream), scale in zip(batches, scales):
            start, seen = 0, set()
            for index in range(0, len(stream), 3):
                triangle = {vertex for vertex, _ in stream[index:index + 3]}
                if len(seen | triangle) > 256:
                    partitioned.append((material, stream[start:index]))
                    partition_scales.append(scale)
                    start, seen = index, set()
                seen.update(triangle)
            partitioned.append((material, stream[start:]))
            partition_scales.append(scale)
        batches, scales = partitioned, partition_scales
    first=len(spans)
    material_ids = []
    for material, _ in batches:
        if material is None:
            material_ids.append(-1)
            continue
        group, image, w, h, wrap, palette = material
        key = (image, w, h, wrap, palette, 0, coverage, False)
        if cached_sources is not None and not palette and (image in live or
                (image not in cached_sources and key not in textures)):
            cached = (image, w, h, wrap)
            material_ids.append(-2 - cached_materials.setdefault(cached, len(cached_materials)))
        else:
            material_ids.append(texture(*material, coverage=coverage, soft_ia8='raw' if shared == 'PARTICLE' else False))
    for mat, (_, stream), scale in zip(material_ids, batches, scales):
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
        if name in clip_models and name != 'aCoGroundAllRangeDL' and len(indices) > 36:
            sections = []
            for start in range(0, len(stream), 36):
                group = stream[start:start + 36]
                bounds = [[func(v[axis] for v, _ in group) for axis in range(3)] for func in (min, max)]
                center = [(lo + hi) * 0.5 for lo, hi in zip(*bounds)]
                extent = [(hi - lo) * 0.5 + 0.01 for lo, hi in zip(*bounds)]
                sections.append((len(group), center, extent))
            clip_sections[len(spans)] = sections
        if scale:
            span_texture_scales[len(spans)] = scale
            model_local_texgen.add(model_id)
        spans.append((vo,io,mat,len(indices),len(verts)))
    models.append((model_id, name, first, len(spans)-first))
    if strict:
        emit_mesh_info(model_id, decoded, coverage, expanded, automatic, shared=shared, inherited=inherited,
                       cached=any(material < -1 for material in material_ids))

def emit_mesh_info(model_id, decoded, coverage, expanded, automatic, shared=None, inherited=False, cached=False):
    batches, final_slots, (image_index, tile_index, size_index), _, _ = decoded
    vertices = [v for _, stream in batches for v, _ in stream]
    if not vertices or (not coverage and not shared and any(not any(v[6:9]) for v in vertices)) or max(final_slots) >= 32:
        raise ValueError((model_id, 'ordered vertex format'))
    bounds = [[fn(v[axis] for v in vertices) for axis in range(3)] for fn in (min,max)]
    center = [(lo + hi) * 0.5 for lo, hi in zip(*bounds)]
    extent = [(hi - lo) * 0.5 + 1 for lo, hi in zip(*bounds)]
    vectors = ', '.join('{' + ', '.join(map(str, v)) + '}' for v in (center, extent))
    outputs = []
    for slot, (sym, index) in sorted(final_slots.items()):
        corneria_vertices.add(sym)
        outputs.append(f'[{slot}] = &{sym}[{index}]')
    mask = sum(1 << slot for slot in final_slots)
    palette = None
    lut_enabled = False
    if shared == 'PALETTE':
        for command, args in lists[model_id.split('__', 1)[0]]:
            if command in ('DPLoadTLUT_pal16', 'DPLoadTLUT_pal256'):
                palette = args[-1]
            elif command == 'DPSetTextureLUT':
                lut_enabled = args[0] == 'G_TT_RGBA16'
    if palette:
        corneria_palettes.add(palette)
    material = texture(*batches[0][0], soft_ia8=True) + 1 if shared in ('GLOW', 'SHADOW', 'PARTICLE') else 0
    mesh_records.append((model_id, mask, image_index, tile_index, size_index, center, extent,
                         final_slots, expanded, coverage, automatic, shared, palette, material, inherited, cached, lut_enabled))
    corneria_rows.append(f'    [MODEL_{model_id}] = {{ 0x{mask:08x}U, {image_index}, {tile_index}, {size_index}, '
                        f'{vectors}, {{{", ".join(outputs)}}}, '
                        f'{int(expanded)}, {int(coverage)}, {int(automatic)}, WORLD_SHARED_{shared or "NONE"}, {palette or "NULL"}, {material}, {int(inherited)}, {int(cached)} }},')

if not args.inventory_only:
    ground = [texture(ROOT/'ast_bolse',f'aBoGroundTex{i}',32,32,repeat,None) for i in (1,2)]
    for name in sorted(names):
        strict = name in corneria_models
        coverage = extra_models.get(name, False)
        emit_model(name, decode(name, strict, coverage), strict, coverage, name in extra_models)
    shield_key, = (key for key in textures if key[0] == 'aBoBaseShieldTex')
    shield = [texture(ROOT/'ast_bolse',*shield_key[:-3],scroll=phase*2) for phase in range(8)]

catalogue = {}
if args.inventory or args.auto_group or args.selection:
    risks, scrolls, live = source_risks(lists, arrays, sources, ROOT)
    compact_base_bytes = len(blob)
    # Keep the original package ceiling when sharing identical baked bytes
    baseline_bytes = unpacked_bytes
    for name, commands in lists.items():
        row = dict(name=name, group=sources[name].parent.name, source=str(sources[name]), variants={}, failures={})
        catalogue[name] = row
        if isinstance(commands, AssetRejected):
            row['failures']['opaque'] = commands.as_dict()
            continue
        image_formats = {tuple(fields[:2] if cmd == 'DPSetTextureImage' else fields[1:3])
                         for cmd, fields in commands if cmd in ('DPSetTextureImage', 'DPLoadTextureBlock')}
        profile = ('PARTICLE' if name in particle_models else 'PALETTE' if name not in shared_models and
                   any(cmd in ('DPLoadTLUT_pal16', 'DPLoadTLUT_pal256') for cmd, _ in commands) else None)
        if profile:
            row['compiler_profile'] = profile.lower()
        variants = ('opaque',) if profile else ('coverage',) if any(fmt in image_formats for fmt in (
            ('G_IM_FMT_RGBA', 'G_IM_SIZ_32b'), ('G_IM_FMT_IA', 'G_IM_SIZ_16b'))) else ('opaque', 'coverage')
        for variant in variants:
            try:
                decoded = decode(name, True, variant == 'coverage', True, risks, shared=profile)
            except (AssetRejected, ValueError, IndexError, KeyError) as error:
                if not isinstance(error, AssetRejected):
                    error = AssetRejected('unsupported-arguments', str(error))
                row['failures'][variant] = error.as_dict()
            else:
                batches, slots, _, dependencies, _ = decoded
                row['variants'][variant] = dict(triangles=sum(len(stream)//3 for _, stream in batches),
                                                spans=len(batches), slots=len(slots), dependencies=sorted(dependencies))
        try:
            decode(name, True, False, True, risks, geometry_only=True)
        except AssetRejected as error:
            row['geometry_failure'] = error.as_dict()
        except (ValueError, IndexError, KeyError) as error:
            row['geometry_failure'] = AssetRejected('unsupported-arguments', str(error)).as_dict()
        else:
            row['immutable_geometry'] = True
            images = {fields[-1] if cmd == 'DPSetTextureImage' else fields[0]
                      for cmd, fields in commands if cmd in ('DPSetTextureImage', 'DPLoadTextureBlock', 'DPLoadTextureBlock_4b')}
            row['texture_dependencies'] = {image: 'scroll' if image in scrolls else
                                           risks[image].reason if image in risks else 'local'
                                           for image in sorted(images)}
            if not images:
                try:
                    decode(name, True, False, True, risks, inherited=True)
                except (AssetRejected, ValueError, IndexError, KeyError):
                    pass
                else:
                    row['may_inherit_texture'] = True
        if name in names:
            row['resident'] = 'reviewed'
            row['resident_variant'] = 'coverage' if extra_models.get(name, False) else 'opaque'
            row['ordered'] = name in corneria_models

    requested = {}
    deferred = {}

    def request_defaults(row):
        if (row['group'] not in auto_groups and row['name'] not in particle_models) or not row['variants']:
            return
        name = row['name']
        if name in deferred_assets:
            row['compilation_deferred'] = deferred_assets[name]
            return
        requested[name, next(iter(row['variants']))] = None
        variants = row['variants'] if row['group'] in all_variant_groups else policy_variants.get(name, ())
        for variant in variants:
            if variant not in row['variants']:
                raise ValueError(f'mission variant is not qualified: {name} / {variant}')
            requested[name, variant] = None

    for path in args.selection:
        selection = json.loads(path.read_text())
        if selection.get('version') != 1 or not isinstance(selection.get('selection'), list):
            raise ValueError(f'{path}: expected version 1 conversion selection')
        for entry in selection['selection']:
            name, variant = entry['asset'], entry['variant']
            if name not in catalogue or variant not in catalogue[name]['variants']:
                raise ValueError(f'selection is not qualified by the current inventory: {name} / {variant}')
            request_defaults(catalogue[name])
            requested[name, variant] = None
    for row in catalogue.values():
        request_defaults(row)

    for name in sorted(ordered_reuse):
        row = catalogue[name]
        if name not in names or name in corneria_models or 'opaque' not in row['variants']:
            raise ValueError(f'cannot reuse reviewed model in ordered renderer: {name}')
        decoded = decode(name, True, False, True, risks)
        if decoded[:2] != decode(name, False, False)[:2]:
            raise ValueError(f'ordered and reviewed geometry differ: {name}')
        emit_mesh_info(name, decoded, False, False, True)
        row['ordered'] = True

    clip_metadata = 3072 if args.corneria and args.budget_kib >= 3 and not args.inventory_only else 0
    added_metadata = clip_metadata
    if not args.inventory_only:
        for name, variant in requested:
            row = catalogue[name]
            if name in names:
                row['selection'] = 'already resident'
                continue
            if args.residency and name in texture_models:
                deferred.setdefault(name, []).append(variant)
                continue
            coverage = variant == 'coverage'
            profile = row.get('compiler_profile', '').upper() or None
            alternate = row.get('resident') == 'automatic'
            before = len(blob), len(spans), len(materials)
            old_textures = textures.copy()
            emit_model(name, decode(name, True, coverage, True, risks, shared=profile), True, coverage, True,
                       automatic=True, alternate=alternate, shared=profile)
            metadata = 192 + (len(spans) - before[1]) * 16 + (len(materials) - before[2]) * 12
            if over_budget(len(blob) - baseline_bytes + added_metadata + metadata):
                del blob[before[0]:]
                baked_offsets = {data: offset for data, offset in baked_offsets.items() if offset < before[0]}
                del spans[before[1]:]
                clip_sections = {span: sections for span, sections in clip_sections.items() if span < before[1]}
                span_texture_scales = {span: scale for span, scale in span_texture_scales.items() if span < before[1]}
                model_local_texgen.discard(models[-1][0])
                del materials[before[2]:]
                textures = old_textures
                models.pop()
                corneria_rows.pop()
                row.setdefault('excluded_variants', {})[variant] = 'package budget'
            else:
                added_metadata += metadata
                if alternate:
                    alternates[name] = models[-1][0]
                    row['resident_variants'].append(variant)
                else:
                    row.update(resident='automatic', resident_variant=variant, resident_variants=[variant], ordered=True)
                    if profile:
                        row['shared_material'] = profile.lower()
        for name, profile in shared_models.items():
            row = catalogue[name]
            try:
                decoded = decode(name, True, False, True, risks, shared=profile)
            except AssetRejected as error:
                row['shared_failure'] = error.as_dict()
                continue
            before = len(blob), len(materials)
            old_textures = textures.copy()
            emit_mesh_info(name, decoded, False, False, True, shared=profile)
            metadata = 192 + (len(materials) - before[1]) * 12
            if over_budget(len(blob) - baseline_bytes + added_metadata + metadata):
                del blob[before[0]:]
                baked_offsets = {data: offset for data, offset in baked_offsets.items() if offset < before[0]}
                del materials[before[1]:]
                textures = old_textures
                corneria_rows.pop()
                row['shared_failure'] = {'reason': 'package budget'}
            else:
                added_metadata += metadata
                row.update(ordered=True, shared_material=profile.lower())
        if texture_models:
            # The ROM load crosses into a second extracted texture
            bank = Path('assets/yaml/us/rev1/ast_corneria.yaml').read_text()
            def rom_extent(name):
                row = next(line for line in bank.splitlines() if f'symbol: {name} }}' in line)
                return tuple(int(re.search(rf'{key}: (0x[0-9A-Fa-f]+|\d+)', row).group(1), 0)
                             for key in ('offset', 'width', 'height'))
            first, next_image = 'aCoGenericTex15', 'aCoGenericTex16'
            address, width, height = rom_extent(first)
            next_address, next_width, next_height = rom_extent(next_image)
            group = ROOT / 'ast_corneria'
            head = read_pixels(pixel_file(group, first, 'rgba16'))
            tail = read_pixels(pixel_file(group, next_image, 'rgba16'))
            if (address + width * height * 2 == next_address and len(head) == width * height and
                len(tail) == next_width * next_height and len(head) < 1024 <= len(head) + len(tail) and
                first not in risks and next_image not in risks):
                texture_banks[first, 32, 32] = (head + tail)[:1024]
                texture_bank_parts[first, 32, 32] = (next_image, len(head))
        for name, mode in texture_models.items():
            row = catalogue[name]
            try:
                decoded = decode(name, True, mode == 'coverage', True, risks, scrolls=scrolls,
                                 inherited=mode == 'inherited', live=live if mode == 'opaque' else None)
            except (AssetRejected, ValueError, IndexError, KeyError) as error:
                row['texture_model_failure'] = (error if isinstance(error, AssetRejected) else
                    AssetRejected('unsupported-arguments', str(error))).as_dict()
                continue
            if name in names:
                if mode != 'opaque' or name in corneria_models or decoded[:2] != decode(name, False, False)[:2]:
                    row['texture_model_failure'] = {'reason': 'resident mesh has a different representation'}
                elif over_budget(len(blob) - baseline_bytes + added_metadata + 192):
                    row['texture_model_failure'] = {'reason': 'package budget'}
                else:
                    emit_mesh_info(name, decoded, False, False, True)
                    added_metadata += 192
                    row.update(ordered=True, texture_model=mode, texture_model_bindings={'resident mesh': 'baked'})
                continue
            if name == 'aCoGroundAllRangeDL':
                try:
                    ground_quads = planar_ground_quads(decoded)
                except AssetRejected as error:
                    row['texture_model_failure'] = error.as_dict()
                    continue
            if len(decoded[0]) > 16:
                row['texture_model_failure'] = {'reason': 'live texture span limit'}
                continue
            before = len(blob), len(spans), len(materials)
            old_cached = cached_materials.copy()
            old_textures = textures.copy()
            emit_model(name, decoded, True, mode == 'coverage', True, automatic=True, inherited=mode == 'inherited',
                       cached_sources=scrolls if mode == 'opaque' else None, live=live)
            metadata = 192 + (len(spans) - before[1]) * 16 + (len(materials) - before[2]) * 12
            new_cached = cached_materials.keys() - old_cached.keys()
            new_scrolls = {m[1] for m, _ in decoded[0] if m and m[1] in scrolls} - scroll_slots.keys()
            metadata += len(new_cached) * 12 + len(new_scrolls) * 16
            if new_scrolls and not scroll_slots:
                metadata += 256
            metadata += sum(len(texture_banks[image, w, h]) * 2 for image, w, h in
                            ({(image, w, h) for image, w, h, _ in new_cached} -
                             {(image, w, h) for image, w, h, _ in old_cached}) if (image, w, h) in texture_banks)
            if over_budget(len(blob) - baseline_bytes + added_metadata + metadata):
                del blob[before[0]:]
                baked_offsets = {data: offset for data, offset in baked_offsets.items() if offset < before[0]}
                del spans[before[1]:]
                clip_sections = {span: sections for span, sections in clip_sections.items() if span < before[1]}
                del materials[before[2]:]
                textures = old_textures
                cached_materials = old_cached
                models.pop()
                corneria_rows.pop()
                row['texture_model_failure'] = {'reason': 'package budget'}
                continue
            added_metadata += metadata
            row.update(ordered=True, texture_model=mode)
            images = {m[1] for m, _ in decoded[0] if m}
            for image in sorted(images & scrolls.keys()):
                scroll_slots.setdefault(image, scrolls[image])
            for key, material in textures.items():
                if scroll_slots.get(key[0]) == key[1:3] and key[3] == ('G_TX_NOMIRROR | G_TX_WRAP',) * 2:
                    scroll_materials[material] = list(scroll_slots).index(key[0])
            bindings = {}
            for material, _ in decoded[0]:
                if material is None:
                    continue
                _, image, w, h, wrap, _ = material
                binding = ('live' if image in live else 'scroll' if image in scroll_slots else 'rom-bank' if (image, w, h) in texture_banks else
                           'cache' if (image, w, h, wrap) in cached_materials else 'baked')
                bindings[f'{image} {w}x{h}'] = binding
            row['texture_model_bindings'] = bindings
            for variant in deferred.pop(name, ()):
                if variant == mode:
                    continue
                coverage = variant == 'coverage'
                alternate = decode(name, True, coverage, True, risks)
                first_span, first_material = len(spans), len(materials)
                emit_model(name, alternate, True, coverage, True, automatic=True, alternate=True)
                added_metadata += 192 + (len(spans) - first_span) * 16 + (len(materials) - first_material) * 12
                alternates[name] = models[-1][0]
                row['resident_variants'] = [mode, variant]
    if deferred:
        raise ValueError(f'cannot attach variants to unqualified texture models: {sorted(deferred)}')

    if args.inventory:
        args.inventory.parent.mkdir(parents=True, exist_ok=True)
        args.inventory.write_text(json.dumps(dict(
            version=1, scope='extracted US asset translation units',
            budget_kib=None if args.residency else args.budget_kib, extra_bytes=len(blob) - baseline_bytes + added_metadata,
            reviewed_baseline_bytes=baseline_bytes, reviewed_deduplicated_bytes=baseline_bytes - compact_base_bytes,
            baked_bytes=len(blob), estimated_additional_metadata_bytes=added_metadata, clip_metadata_reserve=clip_metadata,
            assets=list(catalogue.values())), indent=2) + '\n')
        print('Inventory', dict(Counter('convertible' if r['variants'] else 'rejected' for r in catalogue.values())),
              f'with {sum(r.get("resident") == "automatic" for r in catalogue.values())} automatic residents')
if args.inventory_only:
    raise SystemExit(0)

header.append('static const unsigned sShieldMaterials[] = {'+', '.join(map(str,shield))+'};')
header.extend([f'extern Gfx {name}[];' for name in dict.fromkeys(row[1] for row in models)])
header.append('enum { '+', '.join('MODEL_'+n for n,_,_,_ in models)+', MODEL_COUNT };')
if not args.residency:
    header.append('static const WorldTexture sTextures[] = {\n'+rows(materials)+'\n};')
    header.append('static const WorldSpan sSpans[] = {\n'+rows(spans)+'\n};')
header.append('static const WorldModel sModels[] = {\n'+rows(row[1:] for row in models)+'\n};')
header.append('static const u8 sArcMap[] = {'+', '.join(map(str,arcmap))+'};')
header.append('static const unsigned sGroundMaterials[] = {'+', '.join(map(str,ground))+'};')
OUT.mkdir(parents=True, exist_ok=True)
if args.corneria:
    (OUT/'texture-scroll.inc.c').write_text(
        '\n'.join(f'extern u16 {name}[];' for name in scroll_slots) + '\n' +
        'static const WorldScrollTexture sWorldScrollTextures[] = {\n' +
        ''.join(f'    {{ {name}, {w}, {h} }},\n' for name, (w, h) in scroll_slots.items()) +
        '    { NULL, 0, 0 }\n};\n')
    used_banks = sorted({(image, w, h) for image, w, h, _ in cached_materials} & texture_banks.keys())
    if not args.residency:
        for image, w, h in used_banks:
            label = f'sWorldBank_{image}_{w}_{h}'
            header.append(f'extern u16 {image}[];')
            header.append(f'static const u16 {label}[] = {{ ' +
                          ', '.join(f'0x{v:04x}' for v in texture_banks[image, w, h]) + ' };')
        header.append('static const WorldTextureBank sWorldBanks[] = {')
        header.extend(f'    {{ {image}, {w}, {h}, sWorldBank_{image}_{w}_{h} }},' for image, w, h in used_banks)
        header.append('    { NULL, 0, 0, NULL }\n};')
    header.extend(f'extern u16 {name}[];' for name in sorted({key[0] for key in cached_materials}))
    header.append('static const WorldCacheTexture sWorldCacheTextures[] = {')
    for image, w, h, (wrap_s, wrap_t) in cached_materials:
        wrap = []
        for mode in (wrap_s, wrap_t):
            wrap.extend([str(int(mode.startswith('G_TX_MIRROR'))), str(int('CLAMP' in mode))])
        header.append(f'    {{ {image}, {w}, {h}, {", ".join(wrap)} }},')
    header.append('    { NULL, 0, 0, 0, 0, 0, 0 }\n};')
    header.append('static const u8 sWorldClipModels[MODEL_COUNT] = { ' +
                  ', '.join(f'[MODEL_{model}] = 1' for model, name, _, _ in models if name in clip_models) + ' };')
    header.append(f'static const u32 sWorldSpanTextureScales[{len(spans)}] = {{ ' +
                  ', '.join(f'[{span}] = 0x{scale:08x}U' for span, scale in span_texture_scales.items()) + ' };')
    header.append('static const u8 sWorldLocalTexgen[MODEL_COUNT] = { ' +
                  ', '.join(f'[MODEL_{model}] = 1' for model in sorted(model_local_texgen)) + ' };')
    header.append('static const u8 sWorldClipAdditions[MODEL_COUNT] = { ' +
                  ', '.join(f'[MODEL_{model}] = 1' for model, name, _, _ in models
                            if name in {'aCoGroundAllRangeDL', 'ast_corneria_seg6_gfx_168D0',
                                        'ast_corneria_seg6_gfx_BBD0'} or name in audited_models) + ' };')
    if not args.residency:
        offset = 0
        header.append('static const WorldVertex sWorldGroundQuads[16] = {\n' + rows(ground_quads) + '\n};')
        header.append('static const WorldClipSection sWorldClipSections[] = {')
        for sections in clip_sections.values():
            for count, center, extent in sections:
                vec = lambda v: '{' + ', '.join(f'{value}f' for value in v) + '}'
                header.append(f'    {{ {vec(center)}, {vec(extent)}, {count} }},')
        header.append('    {{0}, {0}, 0}\n};')
        header.append('static const u16 sWorldClipSectionFirst[' + str(len(spans)) + '] = {')
        for span, sections in clip_sections.items():
            if span >= len(spans):
                continue
            header.append(f'    [{span}] = {offset + 1},')
            offset += len(sections)
        header.append('};')
    header.append('static const u8 sWorldScrollMaterials[' + str(len(materials)) + '] = { ' +
                  ', '.join(f'[{material}] = {slot + 1}' for material, slot in sorted(scroll_materials.items())) + ' };')
if corneria_models:
    header.append('static const u16 sWorldAlternates[MODEL_COUNT] = { ' +
                  ', '.join(f'[MODEL_{base}] = MODEL_{alt} + 1' for base, alt in alternates.items()) + ' };')
    header.extend(f'extern u16 {name}[];' for name in sorted(corneria_palettes))
    header.extend(f'extern Vtx {name}[];' for name in sorted(corneria_vertices))
    if not args.residency:
        header.append('static const WorldMeshInfo sWorldMeshInfo[MODEL_COUNT] = {\n' +
                  '\n'.join(corneria_rows) + '\n};')
if args.residency:
    from residency import emit_packages

    emit_packages(OUT, header, args.inventory, sources, models, spans, materials, blob,
                  data_sizes, mesh_records, clip_sections, ground_quads, used_banks, texture_banks,
                  texture_bank_parts, ground, shield)
OUT.mkdir(parents=True, exist_ok=True)
(OUT/'geometry.inc.c').write_text('\n'.join(header)+'\n')
if not args.residency:
    (OUT/'geometry.bin').write_bytes(blob)
print(f'{len(models)} models, {len(spans)} spans, {len(materials)} textures, {len(blob)} bytes, '
      f'{sum(t[1]*t[2]*(4 if t[3] == "GU_PSM_8888" else 2) for t in materials)} texture bytes')
