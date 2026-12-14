#!/usr/bin/env python3
"""Rank native conversion work from a mission census and matching asset inventory."""
import argparse
from collections import Counter, defaultdict
import csv
import json
from pathlib import Path
import struct
import sys

FILE = struct.Struct('<4s3I')
WINDOW = {1: struct.Struct('<15I'), 2: struct.Struct('<16I')}
ROW = struct.Struct('<10I')
PHASES = ('intro', 'rails', 'arena', 'boss', 'clear')
SOURCES = ('other', 'player', 'actor', 'scenery', 'reflected', 'ground', 'boss', 'effects',
           'shots', 'sprites', 'items', 'hud', 'backdrop', 'player-details')
VIEW_REJECTIONS = ('viewport', 'viewport-region', 'viewport-projection', 'viewport-rsp-subviewport',
                   'viewport-hud-canvas', 'viewport-policy')
OUTCOMES = ('native', 'culled', 'material', 'viewport', 'clip', 'lighting', 'list-space',
            'unbaked', 'outside-packet', 'setup', 'folded-setup', 'unresolved', 'inline', 'native-ground',
            'texture-binding', 'residency', 'native-2d') + VIEW_REJECTIONS[1:] + ('native-particles', 'dynamic-surface-timing',
    'water-prepare', 'water-submit', 'water-reuse', 'water-history')
CATEGORIES = {
    1: 'Automatically convertible',
    2: 'Reusable renderer or material support',
    3: 'Specialised geometry or dynamic handling',
    4: 'Retain in compatibility',
}
COMBINERS = ('unknown combiner', 'vertex shade', 'primitive colour', 'RGB decal', 'RGBA decal',
             'texture × shade with texture alpha', 'texture × shade', 'texture × primitive',
             'texture × shade with primitive alpha', 'primitive/environment interpolation')
INLINE = {1: 'Inline triangle commands', 2: 'Texture rectangle', 3: 'Fill rectangle', 4: 'Aquas small-rock particles'}


def read_census(path):
    with path.open('rb') as stream:
        magic, version, anchor, stride = FILE.unpack(stream.read(FILE.size))
        if magic != b'NCES' or version not in WINDOW or not stride:
            raise ValueError('unsupported census header')
        windows = []
        previous = 0
        layout = WINDOW[version]
        while raw := stream.read(layout.size):
            if len(raw) < layout.size:
                print('Trailing partial census window ignored', file=sys.stderr)
                break
            values = layout.unpack(raw)
            level = values[15] if version == 2 else None
            (seq, phase, boss, first, last, frames, presents, samples, front, peak, peak_tick,
             slow, dropped, missed, count) = values[:15]
            if (seq <= previous or phase >= len(PHASES) or count > 1024 or
                    not 0 < frames <= 120 or presents > frames or samples > frames):
                raise ValueError(f'invalid census window {seq}')
            previous = seq
            data = stream.read(ROW.size * count)
            if len(data) != ROW.size * count:
                print(f'Trailing partial window {seq} ignored', file=sys.stderr)
                break
            windows.append(dict(seq=seq, level=level, phase=PHASES[phase], boss=boss, first=first, last=last, frames=frames,
                                presents=presents, samples=samples, front=front, peak=peak, peak_tick=peak_tick,
                                slow=slow, dropped=dropped, missed=missed, rows=list(ROW.iter_unpack(data))))
        return anchor, stride, windows


def symbol_map(path, runtime_anchor):
    symbols = {}
    anchor = None
    for line in path.read_text().splitlines():
        fields = line.split()
        if len(fields) not in (3, 4):
            continue
        value, *_, kind, name = fields
        address = int(value, 16)
        if name == 'gRcpSetupDLs':
            anchor = address
        if kind in 'DRBGSdrbgs':
            symbols[address] = name
            if name == 'D_i5_801C2528' and len(fields) == 4 and int(fields[1], 16) == 27 * 280:
                for row in range(1, 27):
                    symbols[address + row * 280] = name
            if name == 'sZonessWaterRebatch' and len(fields) == 4:
                symbols[address + int(fields[1], 16) // 2] = name
    if anchor is None:
        raise ValueError('symbol map lacks gRcpSetupDLs')
    return {runtime_anchor + address - anchor: name for address, name in symbols.items()}


def resolve(target, outcome, anchor, symbols):
    if outcome in ('inline', 'native-2d', 'native-particles'):
        return INLINE.get(target, 'Unknown inline operation')
    offset = target - anchor
    if outcome in ('setup', 'folded-setup') and offset >= 0 and offset % 72 == 0:
        return f'Setup {offset // 72}'
    if outcome == 'unresolved':
        return 'Unresolved display list'
    return symbols.get(target, 'Runtime or unlabelled display list')


def classify(asset, outcome, material, inventory, source):
    if outcome.startswith('water-') or outcome in ('native', 'culled', 'native-ground', 'folded-setup',
                                                 'native-2d', 'native-particles', 'dynamic-surface-timing'):
        return None
    if outcome == 'setup':
        return 2, 'compatibility state dispatch'
    if asset == 'Texture rectangle':
        return 2, 'investigate texture rectangle dispatch'
    if outcome in VIEW_REJECTIONS:
        return 2, outcome
    if source in ('hud', 'backdrop'):
        return 2, 'investigate HUD or backdrop submission'
    if outcome in ('inline', 'unresolved') or asset == 'Runtime or unlabelled display list':
        return 3, 'inline or runtime-generated commands'
    if outcome in ('outside-packet', 'lighting'):
        return 2, 'ordered extraction boundary' if outcome == 'outside-packet' else 'lighting state'
    if outcome in ('viewport', 'clip', 'list-space', 'texture-binding', 'residency'):
        return 2, outcome
    info = inventory.get(asset)
    if not info:
        return 3, 'outside the extracted-list inventory'
    if source == 'ground':
        if asset == 'aCoGroundOnRailsDL':
            return 4, 'on-rails ground fallback'
        return 3, 'specialised ground or water path'

    compatible = [v for v, shift in (('opaque', 16), ('coverage', 17))
                  if v in info['variants'] and material & (1 << shift)]
    if compatible:
        variant = compatible[0]
        residents = info.get('resident_variants', [info.get('resident_variant')])
        if variant not in residents and info.get('resident') != 'reviewed':
            return 1, variant
        return 2, 'resident variant or extraction boundary'
    if info['variants']:
        return 2, 'incoming material requires renderer support'
    if info.get('texture_model'):
        return 2, 'ordered texture model state or extraction boundary'
    if info.get('shared_material'):
        return 2, f"shared {info['shared_material']} material or extraction boundary"
    reasons = {r['reason'] for r in info['failures'].values()}
    dynamic = {'mutable-display-list', 'mutable-geometry', 'mutable-texture', 'unverified-alias',
               'inherited-vertex', 'nested-display-list', 'vertex-range'}
    category = 3 if reasons & dynamic else 2
    return category, ', '.join(sorted(reasons)) or 'unqualified list'


def clip_planes(material):
    return ', '.join(name for bit, name in enumerate(('positive W', 'near', 'far', 'side guard'), 20)
                     if material & (1 << bit))


def compatibility_groups(asset, outcome, geometry, material, low, source, action):
    if outcome == 'inline':
        return (('Reason', 'inline commands'), ('Material', asset),
                ('Capability', f'{asset} · {source}'))
    if outcome == 'setup':
        return (('Reason', 'compatibility state dispatch'), ('Material', 'RDP state dispatch'),
                ('Capability', 'RDP state dispatch'))
    combine = material & 15
    family = COMBINERS[combine] if combine < len(COMBINERS) else COMBINERS[0]
    if low & 0x4000:
        family += ' · blend'
    elif material & 32:
        family += ' · texture alpha'
    if outcome in VIEW_REJECTIONS:
        capability = 'viewport fallback'
    elif geometry & 0x40000:
        capability = 'generated texture coordinates'
    elif source == 'ground':
        capability = 'ground and water geometry'
    elif source in ('hud', 'backdrop'):
        capability = f'{source} mesh submission'
    elif outcome == 'texture-binding':
        capability = 'live texture binding'
    elif outcome == 'clip':
        capability = f'{outcome} fallback'
    elif 'mutable' in action or 'alias' in action:
        capability = 'mutable storage or alias review'
    else:
        capability = 'world mesh submission'
    reason = f'unbaked · {action}' if outcome == 'unbaked' else outcome
    if outcome == 'clip' and (planes := clip_planes(material)):
        reason += f' · {planes}'
    return (('Reason', reason), ('Material', family), ('Capability', capability))


def report(args):
    anchor, stride, windows = read_census(args.census)
    if not windows:
        raise ValueError('capture contains no complete windows; check the in-game census status')
    if args.level is not None:
        windows = [w for w in windows if w['level'] == args.level]
    if args.phase:
        windows = [w for w in windows if w['phase'] == args.phase]
    stationary = [w for w in windows if w['first'] == w['last']]
    if args.advancing_only:
        windows = [w for w in windows if w['first'] != w['last']]
    if not windows:
        raise ValueError('no complete census windows match')
    symbols = symbol_map(args.symbols, anchor)
    document = json.loads(args.inventory.read_text())
    if document['version'] != 1:
        raise ValueError('unsupported asset inventory')
    inventory = {a['name']: a for a in document['assets']}

    totals = Counter()
    window_groups = defaultdict(Counter)
    backlog = defaultdict(lambda: [0, defaultdict(int)])
    detail_file = args.details.open('w', newline='') if args.details else None
    try:
        detail = csv.writer(detail_file) if detail_file else None
        if detail:
            detail.writerow(('window', 'phase', 'level', 'boss', 'first_tick', 'last_tick', 'asset', 'asset_group',
                             'address', 'draw_source', 'outcome', 'geometry', 'other_h', 'other_l',
                             'combine', 'textured', 'texture_alpha', 'texture_format', 'texture_size',
                             'opaque_match', 'coverage_match', 'clip_planes', 'visits', 'timed_visits', 'exclusive_us'))
        for window in windows:
            seq = window['seq']
            for target, source_id, result, geometry, high, low, material, visits, timed, us in window['rows']:
                outcome, source = OUTCOMES[result], SOURCES[source_id]
                totals[outcome] += visits
                asset = resolve(target, outcome, anchor, symbols)
                group = inventory.get(asset, {}).get('group', 'engine or runtime')
                if detail:
                    detail.writerow((seq, window['phase'], window['level'], window['boss'], window['first'], window['last'],
                                     asset, group, f'{target:08x}', source, outcome, f'{geometry:08x}',
                                     f'{high:08x}', f'{low:08x}', material & 15, (material >> 4) & 1,
                                     (material >> 5) & 1, (material >> 6) & 7, (material >> 9) & 3,
                                     (material >> 16) & 1, (material >> 17) & 1, clip_planes(material), visits, timed, us))
                decision = classify(asset, outcome, material, inventory, source)
                if decision:
                    category, action = decision
                    groups = compatibility_groups(asset, outcome, geometry, material, low, source, action)
                    capability = groups[2][1] if args.group_backlog else ''
                    item = backlog[asset, group, category, action, capability]
                    item[0] += visits
                    item[1][seq] += us
                    if timed:
                        for dimension in groups:
                            window_groups[dimension][seq] += us
    finally:
        if detail_file:
            detail_file.close()

    frames = sum(w['frames'] for w in windows)
    samples = sum(w['samples'] for w in windows)
    by_id = {w['seq']: w for w in windows}
    ordered = sum(totals[reason] for reason in OUTCOMES[:7]) + totals['texture-binding'] + totals['residency'] + sum(totals[v] for v in VIEW_REJECTIONS[1:])
    dropped = sum(w['dropped'] for w in windows)
    missed = max(w['missed'] for w in windows)
    print('# Native rendering coverage')
    presented = sum(w['presents'] for w in windows)
    print(f'{len(windows)} windows, {frames} renders, {presented} presented, {samples} sampled (1/{stride}).')
    levels = sorted({w['level'] for w in windows if w['level'] is not None})
    if levels:
        print('Recorded level IDs ' + ', '.join(map(str, levels)) + '.')
    if stationary:
        print(f'{len(stationary)} single-tick windows {"excluded" if args.advancing_only else "included"}.')
    print(f'{sum(totals.values())} encountered operations, {ordered} ordered mesh candidates, '
          f'{totals["outside-packet"]} recognised outside packets, {totals["unbaked"]} unbaked visits.')
    print('Outcomes ' + ', '.join(f'{kind} {count}' for kind, count in totals.most_common()))
    if dropped or missed:
        print(f'Capture omissions include {dropped} unrepresented visits and {missed} frames dropped by the writer queue.')

    print('\n## Gameplay phases\n')
    for phase in PHASES:
        group = [w for w in windows if w['phase'] == phase]
        if group:
            rendered = sum(w['frames'] for w in group)
            mean = sum(w['front'] for w in group) / rendered / 1000
            peak = max(group, key=lambda w: w['peak'])
            print(f"- {phase} · {rendered} renders in {len(group)} windows · "
                  f"{mean:.2f} ms mean frontend · {peak['peak']/1000:.2f} ms peak at tick {peak['peak_tick']}")
    print('\n## Most expensive frontend windows\n')
    print('| Window | Phase | Boss ID | Ticks | Renders | Mean frontend | Peak frontend at tick | Over 16.67 ms |')
    print('| ---: | --- | ---: | --- | ---: | ---: | ---: | ---: |')
    for w in sorted(windows, key=lambda w: w['front']/w['frames'], reverse=True)[:10]:
        print(f"| {w['seq']} | {w['phase']} | {w['boss']} | {w['first']}–{w['last']} | {w['frames']} | "
              f"{w['front']/w['frames']/1000:.2f} ms | {w['peak']/1000:.2f} ms at {w['peak_tick']} | {w['slow']} |")
    print('\n## Compatibility costs by sampled window\n')
    print('These are alternative groupings of the same timings. Each peak comes from one window.')
    print('\n| Grouping | Workload | Peak cost per sample | Phase and window |')
    print('| --- | --- | ---: | --- |')
    group_rows = []
    for (dimension, label), costs in window_groups.items():
        peak, seq = max(((us / by_id[seq]['samples'] / 1000, seq) for seq, us in costs.items()
                         if by_id[seq]['samples'] >= args.min_samples), default=(0, 0))
        if seq and peak >= args.threshold_ms:
            group_rows.append((dimension, -peak, label, seq))
    for dimension, neg_peak, label, seq in sorted(group_rows):
        print(f"| {dimension} | {label} | {-neg_peak:.3f} ms | {by_id[seq]['phase']} {seq} |")
    if args.window_costs:
        with args.window_costs.open('w', newline='') as stream:
            writer = csv.writer(stream)
            writer.writerow(('window', 'phase', 'level', 'first_tick', 'last_tick', 'samples', 'grouping', 'workload',
                             'exclusive_us', 'ms_per_sample'))
            for (dimension, label), costs in sorted(window_groups.items()):
                for seq, us in sorted(costs.items()):
                    w = by_id[seq]
                    writer.writerow((seq, w['phase'], w['level'], w['first'], w['last'], w['samples'],
                                     dimension, label, us, f"{us / w['samples'] / 1000:.6f}"))

    print('\n## Conversion backlog\n')
    print(f'Priority uses the larger of mission mean and local sampled cost. '
          f'Threshold {args.threshold_ms:g} ms, local minimum {args.min_samples} samples. '
          'Short windows still appear in the frontend table.')
    def table_header():
        print('\n| Asset | Asset group | Category | Reason or variant | Visits | Mean cost | Worst window cost |')
        print('| --- | --- | --- | --- | ---: | ---: | --- |')

    ranked = []
    for (asset, group, category, action, capability), (visits, costs) in backlog.items():
        mean = sum(costs.values()) / samples / 1000 if samples else 0
        peak, seq = max(((us / by_id[seq]['samples'] / 1000, seq) for seq, us in costs.items()
                         if by_id[seq]['samples'] >= args.min_samples), default=(0, 0))
        score = max(mean, peak)
        priority_category = 4 if score < args.threshold_ms else category
        ranked.append((score, asset, group, priority_category, action, visits, mean, peak, seq, capability))
    selection = set()
    selected = []
    ordered_backlog = sorted(ranked, reverse=True)
    if args.group_backlog:
        ordered_backlog.sort(key=lambda row: row[-1])
    else:
        table_header()
    previous = None
    for score, asset, group, category, action, visits, mean, peak, seq, capability in ordered_backlog:
        if args.group_backlog and capability != previous:
            print(f'\n### {capability}')
            table_header()
            previous = capability
        if category == 1 and (asset, action) not in selection:
            selection.add((asset, action))
            selected.append(dict(asset=asset, variant=action))
        local = '—'
        if seq and peak:
            w = by_id[seq]
            local = f"{peak:.3f} ms ({w['phase']} window {seq}, ticks {w['first']}–{w['last']})"
        if score < args.threshold_ms and category == 4:
            action = 'below threshold or unmeasured · ' + action
        print(f'| {asset} | {group} | {category} {CATEGORIES[category]} | {action} | '
              f'{visits} | {mean:.3f} ms | {local} |')
    if args.selection:
        args.selection.write_text(json.dumps(dict(version=1, selection=selected), indent=2) + '\n')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('census', type=Path)
    parser.add_argument('--symbols', type=Path, required=True)
    parser.add_argument('--inventory', type=Path, required=True)
    parser.add_argument('--threshold-ms', type=float, default=0.2)
    parser.add_argument('--min-samples', type=int, default=3)
    parser.add_argument('--level', type=int, help='filter version 2 windows by the game level ID')
    parser.add_argument('--phase', choices=PHASES)
    parser.add_argument('--advancing-only', action='store_true', help='omit windows contained within one game tick')
    parser.add_argument('--details', type=Path)
    parser.add_argument('--group-backlog', action='store_true', help='group asset backlog by renderer capability')
    parser.add_argument('--window-costs', type=Path)
    parser.add_argument('--selection', type=Path)
    args = parser.parse_args()
    if args.threshold_ms < 0 or args.min_samples < 1:
        parser.error('threshold must be nonnegative and minimum samples must be positive')
    try:
        report(args)
    except (OSError, ValueError, IndexError, KeyError, struct.error) as error:
        parser.exit(1, f'census report: {error}\n')


if __name__ == '__main__':
    main()
