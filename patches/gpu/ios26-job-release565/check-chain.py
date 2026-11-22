#!/usr/bin/env python3
"""Run the retirement chain with the parent's actual VM header dependencies."""
from pathlib import Path
import subprocess
import sys

parent, candidate, output = map(Path, sys.argv[1:])
tool = Path(__file__).resolve().parents[3] / 'scripts/check-ios26-retirement-chain.py'
vm, = (Path(path) for path in (parent / 'link.filelist').read_text().splitlines()
       if path.endswith('-ZornGen7DirectVm26.cpo'))
deps = vm.with_suffix('.d').read_text().split()
coherence, = (path for path in deps if path.endswith('/NativeAdrenoCoherencePolicy.h'))
index, = (path for path in deps if path.endswith('/NativeAdrenoHandleIndex.h'))
output.mkdir(parents=True)
for kind, source in [('baseline', parent / 'source'), ('candidate', candidate)]:
    subprocess.run([sys.executable, '-B', tool, '--source-root', source,
                    '--coherence-header', coherence, '--handle-index', index,
                    '--batch-acquire', '--queue-prefix', 'candidate', '--out', output / kind], check=True)
