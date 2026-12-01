#!/usr/bin/env python3
"""Compare matched Aquas benchmark windows and separate overlapping timing scopes."""
import argparse
import csv
from math import ceil
from pathlib import Path
from statistics import mean


def read_rows(directory, name):
    with (directory / f'aquas-{name}.csv').open(newline='') as stream:
        return [{key: int(value) for key, value in row.items()} for row in csv.DictReader(stream)]


def signatures(rows):
    result = {}
    for row in rows:
        tick, signature = row['tick'], row['signature']
        if not signature or (tick in result and result[tick] != signature):
            raise ValueError(f'Unstable or missing fixture signature at tick {tick}')
        result[tick] = signature
    return result


def percentile(values, p):
    return sorted(values)[ceil(len(values) * p) - 1]


def ms(rows, key):
    return mean(row[key] for row in rows) / 1000


def measure(rows, wakes):
    intervals = [row['interval_us'] for row in rows[1:]]
    outside = [row['interval_us'] - sum(row[key] for key in ('frontend_us', 'submit_ge_us', 'overlay_us', 'swap_us'))
               for row in rows[1:]]
    return [
        len(rows), 1e6 / mean(intervals), mean(intervals) / 1000,
        percentile(intervals, .50) / 1000, percentile(intervals, .95) / 1000, percentile(intervals, .99) / 1000,
        sum(row['missed'] for row in wakes), sum(row['simulation'] for row in wakes),
        ms(rows, 'frontend_us'), ms(rows, 'submit_ge_us'), ms(rows, 'overlay_us'), ms(rows, 'swap_us'),
        mean(outside) / 1000,
        *[mean(row[key] for row in rows) for key in ('native', 'culled', 'candidates', 'compatibility_leaves',
                                                   'compatibility_vertices', 'ge_draws', 'folded_setups')],
    ]


def table(head, labels, columns):
    print('| Metric | ' + ' | '.join(head) + ' |')
    print('| --- |' + ' ---: |' * len(head))
    for label, *values in zip(labels, *columns, strict=True):
        print(f'| {label} | ' + ' | '.join(f'{v:.3f}' if isinstance(v, float) else str(v) for v in values) + ' |')
    print()


def producer_report(directory, first, last):
    with (directory / 'aquas-draw.csv').open(newline='') as stream:
        samples = [row for row in csv.DictReader(stream) if first <= int(row['tick']) <= last]
    phases = {}
    for row in samples:
        phases.setdefault(row['phase'], []).append(row)
    ticks = {row['tick']: row for row in samples}
    if not ticks or any(len(rows) != len(ticks) for rows in phases.values()):
        raise ValueError('Incomplete producer samples')
    print(f'## Producer attribution ({len(ticks)} sampled draws)\n')
    print(f'Mean instrumented draw time {mean(int(r["draw_us"]) for r in ticks.values()) / 1000:.3f} ms, '
          f'{mean(int(r["commands"]) for r in ticks.values()):.1f} master-list commands and '
          f'{mean(int(r["matrices"]) for r in ticks.values()):.1f} task matrix slots.\n')
    names = list(phases)
    table(('Calls per draw', 'Exclusive ms per draw'), names,
          [[mean(int(row[key]) for row in phases[name]) / scale for name in names]
           for key, scale in (('calls', 1), ('exclusive_us', 1000))])
    alignment = ('aligned', 'left_unaligned', 'right_unaligned', 'both_unaligned', 'overlap')
    table(('Calls',), alignment, [[sum(int(row[key]) for row in phases['multiply']) for key in alignment]])
    with (directory / 'aquas-multiply.csv').open(newline='') as stream:
        multiply = {key: int(value) for key, value in next(csv.DictReader(stream)).items()}
    print(f'Across the full capture {multiply["matrix_bit_differences"]}/{multiply["samples"]} real matrix pairs '
          f'changed bits ({multiply["element_bit_differences"]} elements).\n')
    table(('Batch mean µs per call',), ('Scalar', 'Stage right operand', 'Aligned'),
          [[multiply[k] / multiply['calls_per_arm'] for k in ('scalar_us', 'staged_us', 'aligned_us')]])


def compare_images(left, right, require_exact=True):
    ticks = (3760, 3780, 3820, 3851)
    width, height, overlay = 480, 272, 18
    results = []
    for tick in ticks:
        name = f'corneria-view-{tick}.rgb565'
        a, b = (path.joinpath(name).read_bytes() for path in (left, right))
        if len(a) != width * height * 2 or len(b) != len(a):
            raise ValueError(f'Unexpected framebuffer dimensions at tick {tick}')
        crop = width * overlay * 2
        if require_exact:
            if a[crop:] != b[crop:]:
                raise ValueError(f'Framebuffer differs below the overlay at tick {tick}')
            continue
        changed = 0
        significant = 0
        maximum = [0, 0, 0]
        for offset in range(crop, len(a), 2):
            first = a[offset] | a[offset + 1] << 8
            second = b[offset] | b[offset + 1] << 8
            if first == second:
                continue
            changed += 1
            delta = [abs(((first >> shift) & mask) - ((second >> shift) & mask))
                     for shift, mask in ((0, 31), (5, 63), (11, 31))]
            significant += max(delta) > 1
            maximum = [max(old, new) for old, new in zip(maximum, delta)]
        results.append((tick, changed, significant, '/'.join(map(str, maximum))))
    if require_exact:
        print(f'All {len(ticks)} paired RGB565 framebuffers match below the {overlay}-line overlay.\n')
    else:
        print(f'## Paired RGB565 framebuffers below the {overlay}-line overlay\n')
        table(('Changed pixels', 'Pixels changing by more than one code', 'Maximum R/G/B delta'),
              [r[0] for r in results], list(zip(*(r[1:] for r in results))))

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('stock', type=Path)
    parser.add_argument('ordered', type=Path)
    parser.add_argument('--diagnostic', type=Path)
    parser.add_argument('--baseline-diagnostic', type=Path)
    parser.add_argument('--ordered-comparison', action='store_true')
    parser.add_argument('--producer', type=Path)
    visual = parser.add_mutually_exclusive_group()
    visual.add_argument('--paired-visual', action='store_true')
    visual.add_argument('--visual-diff', action='store_true')
    parser.add_argument('--labels', nargs=2, metavar=('BASELINE', 'CANDIDATE'))
    parser.add_argument('--first', type=int, default=3740)
    parser.add_argument('--last', type=int, default=3890)
    args = parser.parse_args()
    diagnostic_arms = [(label, path) for label, path in (('Baseline', args.baseline_diagnostic),
                       ('Candidate', args.diagnostic)) if path]
    arms = [args.stock, args.ordered] + [path for _, path in diagnostic_arms]
    full = [read_rows(path, 'presentations') for path in arms]
    if any(len(rows) < 2 for rows in full):
        parser.error('each arm needs at least two recorded presentations')
    first = max(args.first, *(r[0]['tick'] for r in full))
    last = min(args.last, *(r[-1]['tick'] for r in full))
    # Bound by the same range and drop the first interval from rate calculations
    presentations = [[row for row in r if first <= row['tick'] <= last] for r in full]
    if any(len(rows) < 2 for rows in presentations):
        parser.error('no common tick range')
    recorded = [signatures(r) for r in presentations]
    shared_ticks = set.intersection(*(set(r) for r in recorded))
    mismatches = [tick for tick in sorted(shared_ticks) if len({r[tick] for r in recorded}) > 1]
    if (args.paired_visual or args.visual_diff) and shared_ticks != set(range(args.first, args.last + 1)):
        parser.error('paired validation needs matching gameplay signatures at every requested tick')
    if mismatches or not shared_ticks:
        parser.error(f'fixture signatures differ at {mismatches[:10]}' if mismatches else 'no shared simulation ticks')
    wakes = [[row for row in read_rows(path, 'wakes') if first <= row['tick'] <= last] for path in arms]
    for arm, (rows, work) in enumerate(zip(presentations, wakes, strict=True)):
        if not work or any(row['sim_vis'] != 3 or row['present_vis'] != 1 for row in work):
            parser.error('capture does not maintain 20 Hz simulation and 60 Hz presentation targets')
        if arm < 2 and (any(row['sampled'] for row in rows) or (arms[arm] / 'aquas-draw.csv').exists()):
            parser.error('detailed clocks are enabled in a performance arm')
    print(f'# Aquas controlled capture\n\nTicks {first}–{last}. Gameplay signatures agree at all '
          f'{len(shared_ticks)} common presented ticks.\n')
    print('## Presentation results\n')
    names = args.labels or (('Existing ordered replay', 'Prepared ordered replay') if args.ordered_comparison else
             ('Conventional Fast GU', 'Ordered native Fast GU'))
    table(names, ('Presentations', 'Delivered FPS', 'Mean interval (ms)', 'p50 interval (ms)',
                  'p95 interval (ms)', 'p99 interval (ms)', 'Missed scheduled presentation deadlines',
                  'Simulation updates', 'Frontend (ms)', 'GU submit and GE completion (ms)',
                  'Overlay (ms)', 'Swap (ms)', 'Outside measured renderer stages (ms)',
                  'Ordered native instances', 'Ordered culls', 'Ordered candidates',
                  'Compatibility leaf counter', 'Compatibility vertices', 'GU submissions', 'Folded setups'),
          [measure(r, w) for r, w in zip(presentations[:2], wakes[:2], strict=True)])
    print('## Producer work\n\nMeans use the named wake or task class. Producer work can overlap '
          'renderer and ME work. Vblank and task waits include elapsed blocking time.\n')
    for title, rows, work in zip(names, presentations[:2], wakes[:2], strict=True):
        print(f'### {title}\n')
        by_id = {row['wake']: row for row in work}
        for render_only in (False, True):
            group = [r for r in rows if r['wake'] in by_id and bool(by_id[r['wake']]['render_only']) == render_only]
            if group:
                print(f'- {"Render-only" if render_only else "Fresh task"} ({len(group)}) averaged '
                      f'{ms(group, "frontend_us"):.3f} ms frontend with '
                      f'{ms(group, "interval_us"):.3f} ms between presentations.')
        sim = [row for row in work if row['simulation']]
        pack = {r['tick']: r['pack_task_us'] for r in rows}
        if sim:
            print(f'- Simulation wakes ({len(sim)}) averaged {ms(sim, "game_us"):.3f} ms in Game_Update, '
                  f'including {ms(sim, "draw_us"):.3f} ms in draw generation. '
                  f'Mean extraction per presented simulation tick was {mean(pack.values()) / 1000:.3f} ms.')
        print(f'- Per wake, mean vblank blocking was {ms(work, "vblank_us"):.3f} ms, '
              f'task backpressure {ms(work, "task_wait_us"):.3f} ms, '
              f'interpolation preparation {ms(work, "prepare_us"):.3f} ms, '
              f'controller waits {ms(work, "controller_us"):.3f} ms, '
              f'and Audio_Update {ms(work, "audio_update_us"):.3f} ms.')
        other = mean(w['work_us'] - sum(w[k] for k in ('game_us', 'task_wait_us', 'prepare_us',
                     'controller_us', 'audio_update_us')) for w in work)
        print(f'- Unattributed scheduler-thread elapsed time averaged {other / 1000:.3f} ms per wake. '
              'This includes time preempted by rendering after task dispatch.')
        first_row, last_row = rows[0], rows[-1]
        print(f'- Audio-thread ME synchronization occurred '
              f'{last_row["me_waits_total"] - first_row["me_waits_total"]} times for '
              f'{(last_row["me_wait_us_total"] - first_row["me_wait_us_total"]) / 1000:.3f} ms total. '
              'This can overlap either CPU thread.')
        batches = sum(row['particle_batches'] for row in rows)
        if batches:
            print(f'- {batches} ordered particle batches averaged '
                  f'{sum(row["particles"] for row in rows) / batches:.2f} triangles per draw '
                  f'and reached {max(row["largest_batch"] for row in rows)}.')
        print()
    for (label, _), rows in zip(diagnostic_arms, presentations[2:], strict=True):
        sampled = [r for r in rows if r['sampled']]
        print(f'## {label} native attribution ({len(sampled)} sampled presentations)\n')
        if not sampled:
            parser.error('no detailed ordered samples in the matched interval')
        front, ordered, fallback = (ms(sampled, k) for k in ('frontend_us', 'ordered_us', 'fallback_us'))
        print(f'- Frontend {front:.3f} ms, ordered runs excluding leaf fallback {ordered - fallback:.3f} ms, '
              f'run leaf fallback {fallback:.3f} ms, outside ordered runs {front - ordered:.3f} ms.')
        print('- Mean spans inside runs ' + ', '.join(f'{label} {ms(sampled, k):.3f} ms' for label, k in
              [('state', 'state_us'), ('admission/matrices', 'setup_matrix_us'), ('clipping', 'clip_us'),
               ('draw preparation', 'prepare_us'), ('mesh and restore', 'mesh_us'), ('particle enqueue', 'particle_us')]) + '.')
        print(f'- Texture binding {ms(sampled, "texture_us"):.3f} ms is included in mesh time. '
              'Run setup, culls, particle flushes and reservation transitions can also contribute to the residual. '
              'Outside-run time includes ordinary traversal, accepted 2D and small rocks, and compatibility work.')
        if 'folded_us' in sampled[0]:
            print('- Nested measurements ' + ', '.join(f'{name} {ms(sampled, key):.3f} ms'
                  for name, key in [('folded setup', 'folded_us'), ('matrix commands', 'matrix_us'),
                                    ('dynamic texture/colour', 'dynamic_us'), ('material admission', 'material_us'),
                                    ('live-slot restoration', 'restore_us')]) + '.')
            print(f'- Per sample, {mean(r["reused_setups"] for r in sampled):.1f} setup rows already reused, '
                  f'{mean(r["fast_setups"] for r in sampled):.1f} prepared setup applications and '
                  f'{mean(r["fast_matrices"] for r in sampled):.1f} specialised matrix loads.')
        print()
    if args.producer:
        producer = signatures([row for row in read_rows(args.producer, 'presentations') if first <= row['tick'] <= last])
        if any(producer.get(tick) != recorded[0][tick] for tick in shared_ticks):
            parser.error('producer diagnosis does not match the clean gameplay signatures')
        producer_report(args.producer, first, last)
    if args.paired_visual or args.visual_diff:
        compare_images(args.stock, args.ordered, require_exact=args.paired_visual)


if __name__ == '__main__':
    main()
