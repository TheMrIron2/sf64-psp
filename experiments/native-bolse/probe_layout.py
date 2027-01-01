"""Fit renderer code into production reservations with automatic slot growth"""
import argparse
import json
import re
from pathlib import Path
import subprocess

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--base', required=True)
parser.add_argument('--object', required=True, nargs='+')
parser.add_argument('--output', required=True)
args = parser.parse_args()
plan = json.loads(Path(args.base).read_text())
owners = {str(Path('src') / path.split('/src/', 1)[-1]) for path in args.object}
output = subprocess.check_output(['psp-nm', '-S', '--defined-only', *args.object], text=True)
sizes = {p[3]: int(p[1], 16) for line in output.splitlines() if len(p := line.split()) == 4}
def available(name):
    stem = re.split(r'\.(?:part|isra|constprop)\.', name, maxsplit=1)[0]
    return any(found == stem or found.startswith(stem + '.') for found in sizes)

plan['chunks'] = [chunk for chunk in plan['chunks']
                  if chunk['owner'] not in owners
                  or len(chunk['functions']) != 1
                  or available(chunk['functions'][0]['name'])]
changes = []
for index, chunk in enumerate(plan['chunks']):
    previous_end = (plan['chunks'][index - 1]['address'] + plan['chunks'][index - 1]['slot']) if index else 0
    chunk['address'] = max(chunk['address'], previous_end)
    if chunk['owner'] not in owners:
        continue
    for function in chunk['functions']:
        actual = sizes.get(function['name'])
        if actual == function['size']:
            continue
        if actual is None:
            old = function['name']
            stem = re.split(r'\.(?:part|isra|constprop)\.', old, maxsplit=1)[0]
            matches = [name for name in sizes if name == stem or name.startswith(stem + '.')]
            if len(matches) != 1:
                raise ValueError(f'missing pinned renderer function {old}: {matches}')
            function['name'] = matches[0]
            chunk['section'] = '.text.' + matches[0]
            actual = sizes[matches[0]]
        extra = max(0, ((function['offset'] + actual + 63) & ~63) - chunk['slot'])
        if extra:
            shift = min(extra, chunk['address'] - previous_end)
            chunk['address'] -= shift
            chunk['slot'] += extra
            remaining = extra - shift
            for donor_index in range(index - 1, -1, -1):
                if not remaining:
                    break
                donor = plan['chunks'][donor_index]
                if donor['address'] + donor['slot'] < plan['chunks'][donor_index + 1]['address']:
                    break
                if not donor['functions']:
                    continue
                used = max((f['offset'] + f['size'] for f in donor['functions']), default=0)
                take = min(remaining, donor['slot'] - max(64, (used + 63) & ~63))
                donor['slot'] -= take
                for moved in plan['chunks'][donor_index + 1:index + 1]:
                    moved['address'] -= take
                remaining -= take
        changes.append((function['name'], function['size'], actual, extra))
        function['size'] = actual
plan['pinned_end'] = plan['chunks'][-1]['address'] + plan['chunks'][-1]['slot']
Path(args.output).write_text(json.dumps(plan, indent=2) + '\n')
print('Renderer reserved layout:', changes)
