"""Use the capacity report on filtered trials without opcode sampling."""
import importlib.util
from pathlib import Path
import sys

source = Path(__file__).resolve().parents[1] / 'audio-capacity' / 'report.py'
spec = importlib.util.spec_from_file_location('capacity', source)
capacity = importlib.util.module_from_spec(spec)
spec.loader.exec_module(capacity)
for folder in sys.argv[1:]:
    try:
        capacity.report(Path(folder))
    except ValueError as error:
        if str(error) != 'missing opcode sample':
            raise
        print('No opcode sampling in scalar controls')
