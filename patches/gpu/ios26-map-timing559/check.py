"""Run the presenter-owner regression and CDC transport check on the staged sources."""
from pathlib import Path
import subprocess
import sys

parent, source, out = map(Path, sys.argv[1:])
here = Path(__file__).resolve().parent
archive = here.parents[2] / 'docs/evidence/k80-gpu-v554-producer-fence-observation-device-2026-11-22.json'
subprocess.run([sys.executable, '-B', here.parent / 'ios26-producer-fence-observation554/check.py',
                parent, source, out], check=True)
subprocess.run([sys.executable, '-B', here / 'check-transport.py', source, archive], check=True)
