"""Build and verify size-agnostic GU scratchpad functions"""

import argparse
import importlib.util
import json
from pathlib import Path
import re
import struct
import subprocess
import zlib

ROOT = Path(__file__).resolve().parents[3]
spec = importlib.util.spec_from_file_location('assets', ROOT / 'src/psp/gfx/native_asset_compile.py')
assets = importlib.util.module_from_spec(spec)
spec.loader.exec_module(assets)

SCRATCHPAD_LIMIT = 16 * 1024
SENTINEL_BYTES = 64

# Priority ordered candidates matched by base name regardless of compiler clone suffix
CANDIDATES = (
    ('dl', 'psp_gfx_dl_retained_dispatch'),
    ('dl', 'psp_gfx_dl_retained_draw'),
    ('dl', 'psp_gfx_dl_handle_mtx'),
    ('dl', 'psp_gfx_dl_retained_lighting_mode'),
    ('dl', 'psp_gfx_dl_retained_material'),
    ('backend', 'psp_gfx_gu_prepare_colored_draw_with_model'),
    ('backend', 'PspGfxBackendGu_BeginMeshDraw'),
    ('backend', 'PspGfxBackendGu_DrawMeshSpan'),
    ('dl', 'psp_gfx_dl_resolve_effective_material_state'),
    ('backend', 'psp_gfx_gu_prepare_texture'),
    ('backend', 'psp_gfx_gu_prepare_alpha_blend'),
    ('backend', 'psp_gfx_gu_set_matrices'),
)
OBJECTS = {'backend': 'src/psp/gfx/gfx_psp_backend_gu.o', 'dl': 'src/psp/gfx/gfx_psp_dl.o'}


def read(path):
    data, sections, symbols, _ = assets.read_symbols(path, (1, 2, 3))
    header = struct.unpack_from('<16sHHIIIIIHHHHHH', data)
    strings = sections[header[13]]
    names = []
    for section in sections:
        start = strings[4] + section[0]
        names.append(data[start:data.index(b'\0', start)].decode())
    return data, sections, symbols, names


def contents(obj, name):
    section = obj[1][obj[3].index(name)]
    return section, obj[0][section[4]:section[4] + section[5]] if section[1] != 8 else b''


def identical(a, b):
    for i, section in enumerate(a[1]):
        if section[2] & 2:
            other, code = contents(b, a[3][i])
            assert (section[1], section[2], section[5]) == (other[1], other[2], other[5]), a[3][i]
            assert contents(a, a[3][i])[1] == code, a[3][i]


def relocations(obj):
    for section in obj[1]:
        if section[1] != 9:
            continue
        for p in range(section[4], section[4] + section[5], 8):
            offset, info = struct.unpack_from('<II', obj[0], p)
            name, _, _, target_section = obj[2][info >> 8]
            yield section[7], offset, info & 255, name or obj[3][target_section]


def function_code(obj, name):
    address, size, index = next((a, s, i) for n, a, s, i in obj[2] if n == name)
    section = obj[1][index]
    start = section[4] + address - section[3]
    return address, size, obj[0][start:start + size]


def find_symbol(obj, base):
    matches = [n for n, _, s, _ in obj[2] if (n == base or n.startswith(base + '.')) and s > 0]
    if base in matches:
        return base
    return matches[0] if len(matches) == 1 else None


def inspect_safe(obj, name):
    sec_name = '.text.' + name
    if sec_name not in obj[3]:
        return False, 'no-section', b'', (), []
    index = obj[3].index(sec_name)
    _, code = contents(obj, sec_name)
    if not code or (len(code) % 4) != 0:
        return False, 'bad-size', b'', (), []
    masks = [0xffffffff] * (len(code) // 4)
    relocs = []
    for target_section, offset, kind, target in relocations(obj):
        if target_section != index:
            continue
        if kind not in (4, 5, 6):
            return False, f'reloc-kind-{kind}', b'', (), []
        if kind in (5, 6) and (target.startswith('.text') or target == name):
            return False, f'self-hi-lo-{target}', b'', (), []
        if kind == 4 and target in (name, sec_name):
            return False, f'self-jump-{target}', b'', (), []
        masks[offset // 4] = 0xfc000000 if kind == 4 else 0xffff0000
        relocs.append(dict(offset=offset, kind=kind, target=target))
    words = struct.unpack('<' + 'I' * len(masks), code)
    for i, word in enumerate(words):
        offset = i * 4
        op, rs, funct = word >> 26, (word >> 21) & 31, word & 63
        if op in (2, 3):
            if not any(r['offset'] == offset and r['kind'] == 4 and
                       r['target'] not in (name, sec_name) for r in relocs):
                return False, f'unrelocated-jump@{offset}', b'', (), []
        if op == 0 and funct == 8 and rs != 31:
            return False, f'jump-table@{offset}', b'', (), []
        if op == 1 and ((word >> 16) & 31) not in (0, 1, 2, 3):
            return False, f'branch-and-link@{offset}', b'', (), []
        if op in (1, 4, 5, 6, 7, 20, 21, 22, 23) or (op in (17, 18) and rs == 8):
            delta = struct.unpack('<h', struct.pack('<H', word & 65535))[0] * 4
            if not (0 <= offset + 4 + delta < len(code)):
                return False, f'external-branch@{offset}', b'', (), []
    return True, 'ok', code, words, masks


def prepare(source, output):
    text = source.read_text()
    defined = re.findall(r'^\s*\.ent\s+([A-Za-z0-9_.$]+)\s*$', text, re.M)
    exported = []
    for i, (_, base) in enumerate(CANDIDATES):
        matches = [n for n in defined if n == base or n.startswith(base + '.')]
        if base in matches:
            actual = base
        elif len(matches) == 1:
            actual = matches[0]
        else:
            actual = None
        if actual is not None:
            exported.append((i, actual))
            target_pat = re.escape(actual)
        else:
            # Rewrite external calls to global symbols defined in another TU
            target_pat = re.escape(base)
        text = re.sub(
            r'(?m)^(\s*(?:jal|j)\s+)' + target_pat + r'\s*$',
            lambda m, idx=i: m[1] + f'PspScratchpad_Dispatch{idx}',
            text,
        )
    for i, actual in exported:
        text += f'\n.globl PspScratchpad_Original{i}\n.set PspScratchpad_Original{i}, {actual}\n'
    output.write_text(text)


def objects_and_header(build):
    objects = {key: read(build / path) for key, path in OBJECTS.items()}
    for key, obj in objects.items():
        identical(read(build / f'scratchpad-{key}-original.o'), obj)
    header = 'typedef struct { const unsigned char* original; unsigned bytes, offset; '
    header += 'const unsigned* masks; const unsigned* expected; } ScratchpadCode;\n'
    entries = []
    initial_targets = []
    active_info = []
    skipped_info = []
    offset = SENTINEL_BYTES
    crc = 0

    for i, (key, base) in enumerate(CANDIDATES):
        name = find_symbol(objects[key], base)
        if name is None:
            entries.append('    {0, 0u, 0u, 0, 0},\n')
            initial_targets.append('0')
            skipped_info.append((base, 'inlined-or-absent'))
            continue
        header += f'extern const unsigned char PspScratchpad_Original{i}[];\n'
        initial_targets.append(f'PspScratchpad_Original{i}')
        ok, reason, code, words, masks = inspect_safe(objects[key], name)
        if not ok:
            entries.append(f'    {{PspScratchpad_Original{i}, 0u, 0u, 0, 0}},\n')
            skipped_info.append((name, reason))
            continue
        aligned = (len(code) + 63) & ~63
        if offset + aligned + SENTINEL_BYTES > SCRATCHPAD_LIMIT:
            entries.append(f'    {{PspScratchpad_Original{i}, 0u, 0u, 0, 0}},\n')
            skipped_info.append((name, f'budget({len(code)}B)'))
            continue
        expected = [w & m for w, m in zip(words, masks)]
        crc = zlib.crc32(struct.pack('<' + 'I' * len(expected), *expected), crc) & 0xffffffff
        for suffix, values in (('Masks', masks), ('Expected', expected)):
            header += f'static const unsigned sScratchpad{suffix}{i}[] = {{\n'
            header += ''.join('    ' + ', '.join(f'0x{v:08x}u' for v in values[p:p + 8]) + ',\n'
                              for p in range(0, len(values), 8)) + '};\n'
        entries.append(
            f'    {{PspScratchpad_Original{i}, {len(code)}u, {offset}u, sScratchpadMasks{i}, sScratchpadExpected{i}}},\n'
        )
        active_info.append((i, key, name, len(code), offset))
        offset += aligned

    storage = offset + SENTINEL_BYTES
    assert storage <= SCRATCHPAD_LIMIT, storage
    header += f'#define PSP_SCRATCHPAD_COUNT {len(CANDIDATES)}u\n'
    header += f'#define PSP_SCRATCHPAD_TAIL_OFFSET {offset}u\n'
    header += f'#define PSP_SCRATCHPAD_STORAGE {storage}u\n'
    header += f'#define PSP_SCRATCHPAD_HASH 0x{crc:08x}u\n'
    header += '#define PSP_SCRATCHPAD_INITIAL_TARGETS { ' + ', '.join(initial_targets) + ' }\n'
    header += f'static const ScratchpadCode sScratchpadCode[{len(CANDIDATES)}] = {{\n' + ''.join(entries) + '};\n'
    return objects, header, active_info, skipped_info, storage


def verify(build, objects, active_info, skipped_info, storage, layout_plan):
    final = read(build / 'starfox64.psp.elf')
    addresses = {n: a for n, a, _, _ in final[2]}
    for obj in objects.values():
        for index, offset, _, target in relocations(obj):
            if target.startswith('PspScratchpad_Dispatch'):
                caller = obj[3][index].removeprefix('.text.')
                if caller not in addresses:
                    continue
                address, _, code = function_code(final, caller)
                word = struct.unpack_from('<I', code, offset)[0]
                destination = ((address + offset + 4) & 0xf0000000) | ((word & 0x03ffffff) << 2)
                assert destination == addresses[target], (caller, target)
    for i, key, name, expected_size, _ in active_info:
        ok, _, _, words, masks = inspect_safe(objects[key], name)
        assert ok, name
        address, actual_size, code = function_code(final, name)
        assert actual_size == expected_size and addresses[f'PspScratchpad_Original{i}'] == address
        linked = struct.unpack('<' + 'I' * len(words), code)
        assert all(a & m == b & m for a, b, m in zip(words, linked, masks))
        _, stub_size, stub = function_code(final, f'PspScratchpad_Dispatch{i}')
        assert stub_size == 16
        instructions = struct.unpack('<4I', stub)
        assert instructions[0] & 0xffff0000 == 0x3c020000
        assert instructions[1] & 0xffff0000 == 0x8c420000
        assert instructions[2:] == (0x00400008, 0)
        assert ((instructions[0] & 65535) << 16) + struct.unpack_from('<h', stub, 4)[0] == addresses['gPspScratchpadTargets'] + i * 4
    for name in ('BeginFrame', 'Submit', 'Shutdown'):
        dis = subprocess.check_output(['psp-objdump', '-d', '--disassemble=PspGfxDeviceGu_' + name,
                                       str(build / 'starfox64.psp.elf')], text=True)
        assert '<__wrap_PspGfxGuDevice_' + name + '>' in dis, name
    plan = json.loads(layout_plan.read_text())
    pins = [(f['name'], c['address'] + f['offset']) for c in plan['chunks'] for f in c['functions']]
    functions = {n: a for n, a, _, _ in final[2]}
    assert all(functions[n] == a for n, a in pins)
    code_bytes = sum(sz for _, _, _, sz, _ in active_info)
    skip_msg = ', skipped: ' + ', '.join(f'{n}({r})' for n, r in skipped_info) if skipped_info else ''
    print(f'Scratchpad: {len(active_info)}/{len(CANDIDATES)} functions active ({code_bytes} code / {storage} total bytes), {len(pins)} pins{skip_msg}')


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('command', choices=('prepare', 'header', 'verify'))
    parser.add_argument('paths', type=Path, nargs='+')
    parser.add_argument('--layout-plan', type=Path, default=ROOT / 'src/psp/gfx/gfx_psp_layout.json')
    args = parser.parse_args()
    if args.command == 'prepare':
        source, output = args.paths
        prepare(source, output)
    else:
        build, = args.paths
        objects, header, active_info, skipped_info, storage = objects_and_header(build)
        target = build / 'gfx_psp_scratchpad_code.h'
        if args.command == 'header':
            if not target.exists() or target.read_text() != header:
                target.write_text(header)
            skip_msg = ' | skipped: ' + ', '.join(f'{n}({r})' for n, r in skipped_info) if skipped_info else ''
            print(f'Scratchpad header: {len(active_info)}/{len(CANDIDATES)} active ({storage}/{SCRATCHPAD_LIMIT}B){skip_msg}')
        else:
            assert target.read_text() == header, 'rebuild scratchpad image'
            verify(build, objects, active_info, skipped_info, storage, args.layout_plan)


if __name__ == '__main__':
    main()
