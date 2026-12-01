"""Extract command initializers and conservatively qualify their storage."""
from pathlib import Path
import re
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'src/psp/gfx'))
from native_asset_compile import source_uses


class AssetRejected(ValueError):
    def __init__(self, reason, detail):
        super().__init__(detail)
        self.reason = reason

    def as_dict(self):
        return {'reason': self.reason, 'detail': str(self)}


def comments_removed(text):
    return re.sub(r'/\*.*?\*/|//[^\n]*', lambda m: '\n' * m.group().count('\n') or ' ', text, flags=re.S)


def commands_in(body):
    commands = []
    pos = 0
    while body[pos:].strip():
        cmd = re.match(r'\s*gs(\w+)\s*\(', body[pos:])
        if not cmd:
            raise AssetRejected('unsupported-command', 'unparsed initializer ' + body[pos:pos+70].strip())
        start = pos + cmd.end()
        depth = 1
        fields = []
        for pos in range(start, len(body)):
            char = body[pos]
            if char == '(':
                depth += 1
            elif char == ')':
                depth -= 1
                if not depth:
                    if body[start:pos].strip() or fields:
                        fields.append(body[start:pos].strip())
                    break
            elif char == ',' and depth == 1:
                fields.append(body[start:pos].strip())
                start = pos + 1
        else:
            raise AssetRejected('unsupported-command', 'unbalanced arguments for ' + cmd[1])
        commands.append((cmd[1], fields))
        tail = re.match(r'\s*(,|$)', body[pos+1:])
        if not tail:
            raise AssetRejected('unsupported-command', 'expected delimiter after ' + cmd[1])
        pos += 1 + tail.end()
    return commands


def extract_assets(root):
    lists, arrays, sources = {}, {}, {}
    for source in sorted(root.glob('*/*.c')):
        if source.stem != source.parent.name:
            continue
        data = comments_removed(source.read_text())
        for name, body in re.findall(r'\bGfx\s+(\w+)\s*\[[^\]]*\]\s*=\s*\{(.*?)\}\s*;', data, re.S):
            if name in lists:
                raise ValueError('duplicate display list ' + name)
            sources[name] = source
            try:
                lists[name] = commands_in(body)
            except AssetRejected as error:
                lists[name] = error
        for name, body in re.findall(r'\bVtx\s+(\w+)\s*\[[^\]]*\]\s*=\s*\{(.*?)\}\s*;', data, re.S):
            vertices = [tuple(map(int, re.findall(r'-?\d+', line))) for line in body.splitlines() if '{{{' in line]
            arrays[name] = vertices if len(vertices) * 5 == body.count('{') and not '#' in body else None
    return lists, arrays, sources


def source_risks(lists, arrays, sources, root):
    textures = {p.name.split('.')[0] for p in root.glob('*/*.inc.c') if
                p.name.split('.')[-3] in ('rgba16', 'rgba32', 'ia16', 'ia8', 'ci4', 'ci8', 'tlut')}
    names = lists.keys() | arrays.keys() | textures
    risk = {}
    scrolls, other_risks, live = {}, set(), {}
    writers = {'memcpy': 0, 'memmove': 0, 'memset': 0, 'bcopy': 1, 'bzero': 0,
               'Lib_Texture_Scroll': 0, 'Lib_Texture_Mottle': 0, 'Lib_Texture_Warp': 0}
    gbi = Path('include/PR/gbi.h').read_text()
    writers.update({name: 0 for name in re.findall(r'#\s*define\s+(\w+)\s*\(\s*pkt\s*[,)]', gbi)})
    read_args = {'gsSPVertex': 0, 'gSPVertex': 1, 'gsDPSetTextureImage': 3, 'gDPSetTextureImage': 4,
                 'gsDPLoadTextureBlock': 0, 'gsDPLoadTextureBlock_4b': 0, 'gDPLoadTextureBlock': 1,
                 'gDPLoadTextureBlock_4b': 1, 'gsDPLoadTLUT_pal16': 1, 'gsDPLoadTLUT_pal256': 0,
                 'gDPLoadTLUT_pal16': 2, 'gDPLoadTLUT_pal256': 1}
    reviewed_tables = {
        'sAqSanadaDLs': Path('src/overlays/ovl_i3/fox_aq.c'),
        'sEffectTiDustFrames': Path('src/engine/fox_effect.c'),
        'sZoDodoraParts': Path('src/overlays/ovl_i3/fox_zo.c'),
        'sSoRockFlareFrames': Path('src/overlays/ovl_i3/fox_so.c'),
        'sSoFlareS12FrameDLs': Path('src/overlays/ovl_i3/fox_so.c'),
        'sSoVulkainDebrisDLs': Path('src/engine/fox_edisplay.c'),
        **{f'sZo{name}DebrisDLs': Path('src/engine/fox_edisplay.c')
           for name in ('Container', 'Bird', 'ZGull', 'Shrimp', 'Troika', 'Obnema')},
        **{f'gTi{name}DebrisDLs': Path('src/overlays/ovl_i5/fox_ti.c')
           for name in ('Rasco', 'DesertCrawler', 'Goras')},
        **{f'sAq{name}DebrisDLs': Path('src/engine/fox_edisplay.c')
           for name in ('AnglerFish', 'Sculpin', 'SpindlyFish', 'Garoa', 'Squid', 'Boulder', 'Coral', 'Jellyfish')},
    }
    external_tables = {f'gTi{name}DebrisDLs' for name in ('Rasco', 'DesertCrawler', 'Goras')}
    external_reader = Path('src/engine/fox_edisplay.c')
    index = r'(?:this->(?:work_046|work_048|unk_4C|animFrame)|type|partIdx)'

    def strip_table_reads(text, table):
        return re.sub(rf'gSPDisplayList\(gMasterDisp\+\+, {table}\[{index}\]\);', '', text)

    table_pattern = re.compile(rb'\b(?:' + b'|'.join(name.encode() for name in reviewed_tables) + rb')\b')
    declaration = re.compile(rb'(?m)^extern Gfx\* (' + b'|'.join(name.encode() for name in reviewed_tables) +
                             rb')\[\];\r?$')
    for folder in (Path('src'), Path('include')):
        for path in folder.rglob('*'):
            if path.suffix not in ('.c', '.h', '.s', '.S') or (path.name.endswith('.inc.c') and root in path.parents):
                continue
            data = path.read_bytes()
            if path in (Path('include/variables.h'), Path('include/i5.h')):
                data = declaration.sub(b'', data)
            for hit in table_pattern.findall(data):
                table = hit.decode()
                if path == external_reader and table in external_tables:
                    if not re.search(rf'\b{table}\b', strip_table_reads(data.decode(), table)):
                        continue
                if path != reviewed_tables.get(table):
                    reviewed_tables.pop(table, None)
    asset_files = set(sources.values())
    radar = Path('src/psp/gfx/gfx_psp_radar.inc.c')
    for path in sorted(Path('src').rglob('*.c')):
        if (path.name.endswith('.inc.c') and path != radar) or (root in path.parents and path not in asset_files):
            continue
        text = comments_removed(path.read_text())
        def hide_definition(match):
            return match[0][:match.start(1) - match.start()] + ' ' * len(match[1])
        text = re.sub(r'\b(?:u8|u16|u32|Vtx)\s+([A-Za-z_]\w*)(?=\s*\[[^\]\n]*\]\s*[=;])',
                      hide_definition, text)
        hits = names & set(re.findall(r'\b[A-Za-z_]\w*\b', text))
        if not hits:
            continue
        try:
            uses = source_uses(text, hits, writers)
        except ValueError:
            direct_lists = {
                Path('src/engine/fox_bg.c'): (
                    'aCoGroundAllRangeDL', 'aMeBackdropDL', 'aSzBackgroundDL', 'aFoGroundDL', 'aKaGroundDL',
                    'aMaTerrainBumpDL', *(f'aMaFloor{i}DL' for i in range(1, 6)),
                ),
                Path('src/engine/fox_360.c'): (
                    'aSzInvaderIIIDL', 'aKattShipDL', 'aFoInvaderIDL', 'aVenomFighter1DL',
                    'aKaEnemyDL', 'aKaEnemyLowPolyDL', 'aKaCornerianFighterDL',
                    'aStarWolfStandardShipDL', 'aStarWolfUpgradedShipDL',
                ),
                Path('src/overlays/ovl_i4/fox_sz.c'): ('aSzSpaceJunk2DL', 'aSzSpaceJunk4DL'),
            }
            for name in direct_lists.get(path, ()):
                direct = f'gSPDisplayList(gMasterDisp++, {name});'
                if not re.search(rf'\b{name}\b', text.replace(direct, '')):
                    hits.discard(name)
            if path == Path('src/engine/fox_bg.c'):
                ground_reads = re.compile(
                    r'u16\* groundTex;|groundTex = (?:aMaGroundTex|aVe1GroundTex);|'
                    r'gDPLoadTextureBlock\(gMasterDisp\+\+, groundTex,[^;]*\);|'
                    r'gDPSetTextureImage\(gMasterDisp\+\+, G_IM_FMT_RGBA, G_IM_SIZ_16b, 1, groundTex\);'
                )
                if not re.search(r'\b(?:aMaGroundTex|groundTex)\b', ground_reads.sub('', text)):
                    hits.discard('aMaGroundTex')
            other_risks.update(hits)
            for name in hits:
                risk.setdefault(name, AssetRejected('unverified-alias', f'unparsed references in {path}'))
            continue
        # Verify every use of the local Great Fox display list alias
        read_only_orb_line = None
        if path == Path('src/engine/fox_demo.c'):
            group = re.search(r'^void Cutscene_DrawGreatFox\(void\) \{.*?^}', text, re.M | re.S)
            if group:
                body = group[0]
                alias = re.compile(r'Gfx\* dList;|dList = a\w+DL;|gSPDisplayList\(gMasterDisp\+\+, dList\);')
                if not re.search(r'\bdList\b', alias.sub('', body)) and body.count('dList = aOrbDL;') == 1:
                    read_only_orb_line = text.count('\n', 0, group.start() + body.index('dList = aOrbDL;')) + 1
        lines = text.splitlines()
        table_ranges = []
        for table in {
            Path('src/engine/fox_display.c'): ('sFaceDL', 'sExpertFaceDL'),
            Path('src/engine/fox_edisplay.c'): ('sMechDebrisDLs',),
        }.get(path, ()) + tuple(name for name, owner in reviewed_tables.items() if path == owner):
            initializer = re.search(rf'Gfx\* {table}\[\d*\]\s*=\s*\{{[^}}]*\}};', text)
            if initializer:
                remainder = text[:initializer.start()] + text[initializer.end():]
                if table in reviewed_tables:
                    remainder = strip_table_reads(remainder, table)
                else:
                    remainder = re.sub(rf'gSPDisplayList\(gMasterDisp\+\+, {table}\[[^\]\n]+\]\);', '', remainder)
                if not re.search(rf'\b{table}\b', remainder):
                    table_ranges.append((text.count('\n', 0, initializer.start()) + 1,
                                         text.count('\n', 0, initializer.end()) + 1))
        for use in uses:
            name = use['name']
            kind, call = use['kind'], use.get('call')
            if kind in ('definition', 'declaration', 'size_read', 'identity_read', 'display_list_read'):
                continue
            if (name == 'aOrbTex' and kind == 'unknown' and path == Path('src/psp/gfx/gfx_psp_aquas_particles.c')
                    and lines[use['line'] - 1].strip() == 'u32 source = aOrbTex[y * 32 + x];'):
                continue
            if name == 'aOrbDL':
                if kind == 'unknown' and use['line'] == read_only_orb_line:
                    continue
                if (path == Path('src/psp/gfx/gfx_psp_dl.c') and
                        lines[use['line'] - 1].strip() ==
                        'if (sCensusMode) World_CensusOpen(&radarScope, ctx, aOrbDL, depth, WC_NATIVE_2D);'):
                    continue
                if path == radar and lines[use['line'] - 1].strip() in (
                    'if (aOrbDL[8].words.w0 >> 24 != PSP_GFX_OP_F3D_VTX ||',
                    'aOrbDL[9].words.w0 != triangles.words.w0 || aOrbDL[9].words.w1 != triangles.words.w1 ||',
                    '!psp_gfx_dl_is_end(psp_gfx_dl_opcode(aOrbDL + 10))) return 0;',
                    'cmd[4].words.w0 == call && cmd[4].words.w1 == (uintptr_t)aOrbDL) {',
                    '__builtin_memcpy(texture, aOrbDL, PSP_RADAR_ORB_TEXTURE_COMMANDS * sizeof(Gfx));',
                    'psp_gfx_dl_handle_vtx(ctx, aOrbDL + PSP_RADAR_ORB_TEXTURE_COMMANDS);',
                ):
                    continue
                if path == Path('src/psp/gfx/gfx_psp_aquas_particles.c'):
                    line = lines[use['line'] - 1].strip()
                    if (kind == 'unknown' and re.fullmatch(
                            r'for \(i = 0; i < 9; i\+\+\) orbState\[i\] = aOrbDL\[i\];|orbState\[9\] = aOrbDL\[10\];', line)):
                        continue
                    if kind == 'call_alias' and line == 'gSPDisplayList(output++, draw ? aOrbDL : orbState);':
                        continue
            if name == 'aMeCrusherRingLaserDL' and path == Path('src/overlays/ovl_i2/fox_me.c'):
                line = lines[use['line'] - 1].strip()
                if kind == 'call_alias' and line in (
                    'unsigned repeat = PspRenderer_RepeatTextureBlock(aMeCrusherRingLaserDL, 8);',
                    'PSP_RENDERER_DL_TEXTURE_INSTANCE(gMasterDisp++, aMeCrusherRingLaserDL, i == 0 ? 0 : repeat);',
                    'PSP_RENDERER_DL_TEXTURE_INSTANCE(gMasterDisp++, aMeCrusherRingLaserDL, repeat);',
                ):
                    continue
            if kind == 'call_alias' and call in read_args and use.get('argument') == read_args[call]:
                continue
            if name in lists and kind == 'initializer_alias':
                if any(first <= use['line'] <= last for first, last in table_ranges):
                    continue
                if path == Path('src/overlays/ovl_ending/fox_end2_data.c') and re.match(
                        r'\s*\{\s*' + re.escape(name) + r', NULL,', lines[use['line'] - 1]
                ) and name in ('aAwPeppyHeadDL', 'aAwFalcoHeadDL'):
                    continue
            if name in lists and kind == 'initializer_alias' and (path in asset_files or
                    path.name in ('fox_edata_info.c', 'fox_enmy2.c')):
                continue
            if (path == Path('src/engine/fox_tank.c') and name == 'aLandmasterModelTex4' and
                    kind == 'call_alias' and use.get('argument') == 0 and
                    re.fullmatch(r'func_tank_80043280\(aLandmasterModelTex4, (aTiLandmasterWheelTex|D_Tex_800DACB8), '
                                 r'gGameFrameCount \* -55\.0f\);', lines[use['line'] - 1].strip())):
                live[name] = (32, 32)
                risk[name] = AssetRejected('mutable-texture', 'Landmaster wheel rotation')
                continue
            if (path == Path('src/overlays/ovl_i5/fox_ma.c') and name == 'D_MA_6012C98' and
                    kind == 'call_alias' and use.get('argument') == 0 and
                    lines[use['line'] - 1].strip() == 'Macbeth_Texture_Scroll2(D_MA_6012C98, 4, 8);'):
                live[name] = (4, 8)
                risk[name] = AssetRejected('mutable-texture', 'Macbeth beam scroll')
                continue
            scroll = re.fullmatch(r'Lib_Texture_Scroll\(\s*' + re.escape(name) +
                                  r'\s*,\s*(\d+)\s*,\s*(\d+)\s*,\s*[0-3]\s*\);',
                                  lines[use['line'] - 1].strip()) if call == 'Lib_Texture_Scroll' else None
            if scroll and name in textures:
                scrolls.setdefault(name, set()).add(tuple(map(int, scroll.groups())))
            else:
                other_risks.add(name)
            reason = ('mutable-geometry' if name in arrays else 'mutable-texture' if name in textures
                      else 'mutable-display-list') if kind in ('writer', 'writer_argument') else 'unverified-alias'
            if name not in risk or reason.startswith('mutable'):
                risk[name] = AssetRejected(reason, f"{name} {kind} at {path}:{use['line']}")
    return risk, {name: next(iter(sizes)) for name, sizes in scrolls.items()
                  if len(sizes) == 1 and name not in other_risks}, {n: size for n, size in live.items() if n not in other_risks}
