"""Verify the quiet campaign build before staging it for Memory Stick use."""

import argparse
import hashlib
import json
from pathlib import Path
import shutil
import struct
import subprocess

parser = argparse.ArgumentParser(description=__doc__)
variant = parser.add_mutually_exclusive_group()
variant.add_argument('--compact', action='store_true', help='stage the compact envelope campaign')
variant.add_argument('--lifecycle', action='store_true', help='stage the worker lifecycle campaign separately')
variant.add_argument('--assets', action='store_true', help='stage the unified startup PCM campaign separately')
variant.add_argument('--resampling', action='store_true', help='stage the scheduled FIR campaign separately')
args = parser.parse_args()
pcm = args.assets or args.resampling
compact = args.compact or args.lifecycle or pcm
if pcm:
    campaign = 'audio-resampling' if args.resampling else 'audio-assets'
    source = Path('build/experiments')/campaign/'quiet'
    dest = Path('build/psp')/campaign
elif args.lifecycle:
    source = Path('build/experiments/audio-lifecycle/quiet')
    dest = Path('build/psp/audio-lifecycle')
else:
    source = Path('build/experiments/vme-agu/quiet' if compact else 'build/experiments/native-bolse/manual')
    dest = Path('build/psp/audio-compact' if compact else 'build/psp/audio-optimisation')
gen = Path('build/experiments/native-bolse/manual-gen')
helper = Path('build/psp/unified/kcall.prx')
archive = Path('build/experiments/native-bolse/manual-gen/native-world.pak').read_bytes()
report = json.loads((source/'native-package-report.json').read_text())
pbp = (source/'EBOOT.PBP').read_bytes()
start, end = struct.unpack_from('<II', pbp, 32)
if pbp[:4] != b'\0PBP' or pbp[start:end] != (source/'starfox64.psp.prx').read_bytes():
    raise ValueError('executable mismatch')
if pbp[end:] != archive or archive[:16].hex() != report['signature'] or len(report['packages']) != 17:
    raise ValueError('campaign mismatch')
if hashlib.sha256(helper.read_bytes()).hexdigest() != '3f35bdcea388a5d9a86b672282a35d5a66d8f4ef27fc36190bd07f2a126bab93':
    raise ValueError('verify changed kcall against the hardware pairing')
flags = (source/'compile-flags.stamp').read_text().split()
for key in ('PSP_LOG_ENABLED', 'PSP_TRACE_ENABLED', 'PSP_RENDERER_DIAGNOSTICS'):
    if f'-D{key}=1' in flags:
        raise ValueError(key)
if '-DPSP_GFX_BACKEND_GU=1' not in flags or '-DPSP_AUDIO=1' not in flags:
    raise ValueError('GU and audio required')
for key in ('PSP_FPS_OVERLAY', 'PSP_AUDIO_PROFILE', 'PSP_VME', 'PSP_AUDIO_VME', 'PROFILE_CENSUS',
            'PSP_NATIVE_COVERAGE_AB', 'PROFILE_PHASES', 'PROFILE_GPROF', 'PROFILE_FRAME_TRACE',
            'PROFILE_HW_COUNTERS', 'PROFILE_COMPONENTS', 'PROFILE_POOL_LOOKUP', 'PROFILE_TRIVIAL_REJECTS'):
    if f'-D{key}=0' not in flags:
        raise ValueError(key)
symbols = subprocess.check_output(['psp-nm', '--defined-only', source/'starfox64.psp.elf'], text=True)
for name in ('Pace_', 'gPaceActive', 'Probe_Select', 'probe_execute', 'NativeCensus', 'World_Capture'):
    if name in symbols:
        raise ValueError(name)
for name in ('sWorldPackageSignature', 'sWorldPackages', 'sWorldPackageStore', 'PspAudioMe_Submit'):
    if name not in symbols:
        raise ValueError(name)
if pcm:
    if '-DPSP_GFX_BACKEND_PSPGL=1' not in flags or not (source/'audio_pcm.inc').stat().st_size:
        raise ValueError('unified build and PCM manifest required')
    for name in ('PspAudioMixer_Predecode', 'PspAudioPcm_Find', 'PspAudioPcm_Init'):
        if name not in symbols:
            raise ValueError(name)
if compact:
    if 'PspAudioEnvelope_Mix' not in symbols:
        raise ValueError('missing compact envelope')
    for name in ('live_execute', 'gAgu', 'probe_count', 'noteCount', 'checkedVoices', 'fir_begin', 'firExample'):
        if name in symbols:
            raise ValueError(name)
if '#define NATIVE_WORLD_QUIET' not in (gen/'renderer_bridge.c').read_text():
    raise ValueError('campaign instrumentation enabled')
dest.mkdir(parents=True, exist_ok=True)
paths = [source/'EBOOT.PBP', helper, source/'native-package-report.json']
for path in paths:
    shutil.copy2(path, dest)
with (dest/'sha256.txt').open('w') as stream:
    subprocess.run(['sha256sum', *(p.name for p in paths)], cwd=dest, stdout=stream, check=True)
subprocess.run(['sha256sum', '-c', 'sha256.txt'], cwd=dest, check=True)
print(dest, 'packages', len(report['packages']), 'PSAR bytes', len(archive))
