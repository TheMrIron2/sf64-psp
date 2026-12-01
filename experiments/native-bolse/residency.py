"""Build relocatable native world packages and their executable resource directory."""
from collections import defaultdict
from hashlib import sha256
import json
from pathlib import Path
import struct

POLICY = json.loads(Path(__file__).with_name('mission-packages.json').read_text())


class Packages:
    def __init__(self):
        self.names = ['shared', *POLICY['missions']]
        self.ids = {name: i for i, name in enumerate(self.names)}
        self.groups = {group: 0 for group in POLICY['shared_groups']}
        for name, policy in POLICY['missions'].items():
            for group in policy['groups']:
                if group in self.groups:
                    raise ValueError(f'duplicate package owner for {group}')
                self.groups[group] = self.ids[name]
        self.payloads = [bytearray() for _ in self.names]
        self.accounts = [defaultdict(int) for _ in self.names]
        self.locations = {}
        self.uses = defaultdict(set)
        self.duplicate_bytes = 0

    def owner(self, group):
        return self.groups[group]

    def require(self, kind, data, package):
        key = (kind, bytes(data))
        self.uses[key].add(package)
        return key

    def put(self, package, kind, data, alignment=4):
        key = package, kind, bytes(data)
        if key in self.locations:
            self.duplicate_bytes += len(data)
            return self.locations[key]
        output = self.payloads[package]
        padding = -len(output) % alignment
        output.extend(bytes(padding))
        offset = len(output)
        output.extend(data)
        if len(output) > 1 << 24 or package >= 255:
            raise ValueError('native package reference overflow')
        self.accounts[package][kind] += len(data)
        self.accounts[package]['alignment'] += padding
        ref = ((package + 1) << 24) | offset
        self.locations[key] = ref
        return ref

    def place_resources(self):
        return {key: self.put(next(iter(owners)) if len(owners) == 1 else 0, *key, alignment=16)
                for key, owners in self.uses.items()}

    def finish(self, output, header, rows):
        fingerprint = sha256(('\n'.join(header)).encode())
        directory = []
        contents = bytearray()
        for payload in self.payloads:
            checksum = 2166136261
            for byte in payload:
                checksum = ((checksum ^ byte) * 16777619) & 0xffffffff
            directory.append((16 + len(contents), len(payload), checksum))
            fingerprint.update(payload)
            contents.extend(payload)
        signature = b'NWPK' + fingerprint.digest()[:12]
        (output/'native-world.pak').write_bytes(signature + contents)
        header.append('static const unsigned char sWorldPackageSignature[16] = {' +
                      ', '.join(map(str, signature)) + '};')
        header.append('static const NativePackageInfo sWorldPackages[] = {')
        header.extend(f'    {{ "{name}", {offset}, {size}, 0x{checksum:08x}U }},'
                      for name, (offset, size, checksum) in zip(self.names, directory))
        header.append('};')
        header.append('static unsigned World_PackageForLevel(int level) {')
        header.append('    switch (level) {')
        for name, policy in POLICY['missions'].items():
            for level in (policy['level'], *policy.get('level_aliases', ())):
                header.append(f'        case {level}: return {self.ids[name] + 1};')
        header.extend(['        default: return 0;', '    }', '}'])
        header.append('unsigned World_MissionFlags(int level) {')
        header.append('    switch (level) {')
        for policy in POLICY['missions'].values():
            flags = {'ordered': 'WORLD_POLICY_ORDERED', 'bolse': 'WORLD_POLICY_BOLSE'}[policy['renderer']]
            for level in (policy['level'], *policy.get('level_aliases', ())):
                header.append(f'        case {level}: return {flags} | WORLD_POLICY_CENSUS;')
        header.extend(['        default: return 0;', '    }', '}'])
        header.append('const char* World_MissionLabel(int level) {')
        header.append('    switch (level) {')
        for name, policy in POLICY['missions'].items():
            for level in (policy['level'], *policy.get('level_aliases', ())):
                header.append(f'        case {level}: return "{name[:2].upper()}";')
        header.extend(['        default: return "GU";', '    }', '}'])
        shared = len(self.payloads[0])
        report = dict(format=1, signature=signature.hex(), archive_bytes=16 + len(contents),
                      deduplicated_metadata_bytes=self.duplicate_bytes,
                      packages={name: dict(payload_bytes=len(payload), breakdown=dict(account),
                                           models=[model for model, owner in rows if owner == i])
                                for i, (name, payload, account) in
                                enumerate(zip(self.names, self.payloads, self.accounts))},
                      max_active_payload_bytes=shared+max(map(len, self.payloads[1:]), default=0))
        (output/'native-package-report.json').write_text(json.dumps(report, indent=2) + '\n')
        return report


def c_array(kind, name, items):
    return f'static const {kind} {name}[] = {{ ' + ', '.join(map(str, items)) + ' };'


def emit_packages(output, header, inventory, sources, models, spans, materials,
                  blob, data_sizes, mesh_records, clip_sections, ground_quads, used_banks,
                  texture_banks, texture_bank_parts, ground, shield):
    packages = Packages()
    owners = {model: 0 if name in POLICY.get('shared_models', ()) else packages.owner(sources[name].parent.name)
              for model, name, _, _ in models}
    span_owners = {i: owners[model] for model, _, first, count in models for i in range(first, first + count)}
    material_owners = defaultdict(set)
    for i, (_, _, material, _, _) in enumerate(spans):
        if material >= 0:
            material_owners[material].add(span_owners[i])
    for model, _, _, _, _, _, _, _, _, _, _, _, _, material, _, _, _ in mesh_records:
        if material:
            material_owners[material - 1].add(owners[model])
    for material in ground + shield:
        material_owners[material].add(packages.ids['bolse'])

    def require(kind, offset, owner):
        return packages.require(kind, blob[offset:offset + data_sizes[offset]], owner)

    span_keys = [(require('vertices', vertices, span_owners[i]), require('indices', indices, span_owners[i]))
                 for i, (vertices, indices, _, _, _) in enumerate(spans)]
    texture_keys = []
    for i, (offset, *_) in enumerate(materials):
        for owner in sorted(material_owners[i]):
            key = require('textures', offset, owner)
        if not material_owners[i]:
            raise ValueError(f'unreferenced material {i}')
        texture_keys.append(key)
    refs = packages.place_resources()

    span_refs = [packages.put(span_owners[i], 'spans', struct.pack('<IIhHH2x', refs[vertices], refs[indices],
                                                                  material, count, vertex_count))
                 for i, ((vertices, indices), (_, _, material, count, vertex_count)) in enumerate(zip(span_keys, spans))]
    psm_values = {'GU_PSM_5551': 1, 'GU_PSM_4444': 2, 'GU_PSM_8888': 3}
    alpha_values = ('WORLD_ALPHA_DEFAULT', 'WORLD_ALPHA_RGBA16', 'WORLD_ALPHA_RGBA32', 'WORLD_ALPHA_IA16')
    texture_refs = [packages.put(next(iter(users)) if len(users) == 1 else 0, 'materials',
                                 struct.pack('<IHH4B', refs[key], w, h, psm_values[psm], clamp_s, clamp_t,
                                             alpha_values.index(alpha)))
                    for i, (key, (_, w, h, psm, clamp_s, clamp_t, alpha)) in enumerate(zip(texture_keys, materials))
                    for users in (material_owners[i],)]
    slot_ids, palette_ids, mesh_refs, writes = {}, {}, {}, {}
    exclusions = {}
    profiles = (None, 'PALETTE', 'GLOW', 'ARC', 'LASER', 'SHADOW', 'PARTICLE')
    for (model, mask, image, tile, size, center, extent, slots, expanded, coverage, automatic,
         profile, palette, material, inherited, cached, lut_enabled) in mesh_records:
        slot_refs = [0] * 32
        for slot, source in sorted(slots.items()):
            slot_refs[slot] = slot_ids.setdefault(source, len(slot_ids) + 1)
        palette_id = palette_ids.setdefault(palette, len(palette_ids) + 1) if palette else 0
        data = struct.pack('<I4H6f32H4BHH2B2x', mask, image, tile, size, lut_enabled, *center, *extent, *slot_refs,
                           expanded, coverage, automatic, profiles.index(profile), palette_id, material,
                           inherited, cached)
        mesh_refs[model] = packages.put(owners[model], 'mesh_metadata', data)
        writes[model] = mask
        exclusions[model] = int(expanded) | (2 if profile is not None else 0)
    clip_refs = [0] * len(spans)
    for span, sections in clip_sections.items():
        if span < len(spans):
            data = b''.join(struct.pack('<6fH2x', *center, *extent, count) for count, center, extent in sections)
            clip_refs[span] = packages.put(span_owners[span], 'clip_sections', data)

    radio_atlas = (output.parent/'gen'/'radio-atlas.bin').read_bytes()
    if len(radio_atlas) != 256 * 128 * 2:
        raise ValueError('unexpected radio atlas dimensions')
    atlas_ref = packages.put(0, 'radio_atlas', radio_atlas, alignment=16)
    header.append(f'#define WORLD_RADIO_ATLAS 0x{atlas_ref:08x}U')

    ground_owner = packages.owner('ast_corneria')
    quad_data = b''.join(struct.pack('<ff4B3f', u, v, *(int(n) for n in normal.strip('{}').split(',')), x, y, z)
                         for u, v, normal, x, y, z in ground_quads)
    if len(quad_data) != 16 * 24:
        raise ValueError('missing verified all-range ground quads')
    for label, purpose, data in [('Quads', 'all_range_ground', quad_data),
                                 *((name.title(), 'on_rails_ground', (output.parent/'gen'/f'ground-{name}.bin').read_bytes())
                                   for name in ('vertices', 'indices', 'fallback'))]:
        ref = packages.put(ground_owner, purpose, data, alignment=16)
        header.append(f'#define WORLD_GROUND_{label.upper()} 0x{ref:08x}U')

    for key in used_banks:
        tail, _ = texture_bank_parts[key]
        header.append(f'extern u16 {tail}[];')
    header.append('static const WorldTextureBank sWorldBanks[] = {')
    for image, w, h in used_banks:
        data = struct.pack(f'<{w*h}H', *texture_banks[image, w, h])
        ref = packages.put(ground_owner, 'texture_banks', data, alignment=16)
        tail, head_words = texture_bank_parts[image, w, h]
        header.append(f'    {{ {image}, {tail}, 0x{ref:08x}U, {w}, {h}, {head_words} }},')
    header.append('    { NULL, NULL, 0, 0, 0, 0 }\n};')
    header.append(f'#define WORLD_BANK_FALLBACK_WORDS {max((w*h for _, w, h in used_banks), default=0)}')

    for label, kind, values in [('sWorldSpanRefs', 'u32', span_refs), ('sWorldTextureRefs', 'u32', texture_refs),
                                ('sWorldClipSectionRefs', 'u32', clip_refs),
                                ('sWorldMeshRefs', 'u32', [mesh_refs.get(model, 0) for model, *_ in models]),
                                ('sWorldModelWrites', 'u32', [writes.get(model, 0) for model, *_ in models]),
                                ('sWorldModelFlags', 'u8', [exclusions.get(model, 0) for model, *_ in models]),
                                ('sWorldModelPackages', 'u8', [owners[model] + 1 for model, *_ in models]),
                                ('sWorldOriginalVertices', 'Vtx* const', ['NULL', *(f'&{name}[{i}]' for name, i in slot_ids)]),
                                ('sWorldOriginalPalettes', 'u16* const', ['NULL', *palette_ids])]:
        header.append(c_array(kind, label, values))

    report = packages.finish(output, header, owners.items())
    result = json.loads(inventory.read_text())
    result['residency'] = report
    for row in result['assets']:
        if row['name'] in owners:
            row['package'] = packages.names[owners[row['name']]]
    inventory.write_text(json.dumps(result, indent=2) + '\n')


def verify_linked(report_path, eboot_path, archive_path, elf_path):
    import subprocess

    report = json.loads(report_path.read_text())
    eboot = eboot_path.read_bytes()
    psar = struct.unpack_from('<I', eboot, 36)[0]
    archive = archive_path.read_bytes()
    if eboot[:4] != b'\0PBP' or eboot[psar:] != archive or archive[:16].hex() != report['signature']:
        raise ValueError('EBOOT and native package report do not match')
    symbols = subprocess.check_output(['psp-nm', '-S', '--defined-only', elf_path], text=True)
    directory = {'sArcMap', 'sGroundMaterials', 'sModels', 'sShieldMaterials', 'sWorldAlternates',
                 'sWorldBanks', 'sWorldCacheTextures', 'sWorldClipAdditions', 'sWorldClipModels',
                 'sWorldClipSectionRefs', 'sWorldMeshRefs', 'sWorldModelFlags', 'sWorldModelPackages',
                 'sWorldModelWrites', 'sWorldOriginalPalettes', 'sWorldOriginalVertices',
                 'sWorldPackageSignature', 'sWorldPackages', 'sWorldScrollMaterials', 'sWorldScrollTextures',
                 'sWorldSpanRefs', 'sWorldTextureRefs'}
    runtime = {'gWorldBolseTail', 'sWorldBankFallback', 'sWorldMissionPackage', 'sWorldPackageMemory',
               'sWorldPackageStore', 'sWorldPresentationPackage', 'sWorldRequestedPackage'}
    report['linked_directory_bytes'] = 0
    report['linked_residency_state_bytes'] = 0
    for line in symbols.splitlines():
        fields = line.split()
        if len(fields) != 4:
            continue
        _, size, _, raw_name = fields
        name = raw_name.split('.')[0]
        if name in ('worldData', 'sWorldGroundQuads', 'sCorneriaGroundVertices', 'sWorldMeshInfo'):
            raise ValueError(f'linked copy of packaged data {name}')
        if name in directory:
            report['linked_directory_bytes'] += int(size, 16)
        if name in runtime:
            report['linked_residency_state_bytes'] += int(size, 16)
    report_path.write_text(json.dumps(report, indent=2) + '\n')


if __name__ == '__main__':
    import sys

    verify_linked(*map(Path, sys.argv[1:]))
