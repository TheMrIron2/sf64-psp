"""Use the native branch base for control and keep the rejected envelope change isolated."""

from pathlib import Path
import subprocess
import tempfile

BASE = '51ed6b08efd42ddb80f3148923b085afddd5a408'


def original(name):
    return subprocess.check_output(['git', 'show', f'{BASE}:src/psp/{name}'], text=True)


def candidate():
    name = 'audio_mixer.c'
    diff = Path(__file__).with_name('mixer.patch')
    with tempfile.TemporaryDirectory() as work:
        source = Path(work) / name
        source.write_text((Path('src/psp') / name).read_text())
        subprocess.run(['patch', '-s', '--batch', source, diff.resolve()], check=True)
        return source.read_text()
