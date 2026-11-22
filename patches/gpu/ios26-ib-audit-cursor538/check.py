"""Replay the actual audit routine, including its physical-page callback sequence."""
from pathlib import Path
import subprocess
import sys

before, after, work = map(Path, sys.argv[1:])
work.mkdir(parents=True, exist_ok=True)
source = 'direct-runtime/ZornGen7DirectVm26.cpp'
def body(directory, method):
    text = (directory / source).read_text()
    start = text.index('IOReturn ZornGen7DirectVm26::auditRange(')
    end = text.index('IOReturn ZornGen7DirectVm26::peekWords(', start)
    return text[start:end].replace('ZornGen7DirectVm26::auditRange', 'Vm::'+method)

test = work/'audit.cpp'
test.write_text(Path(__file__).with_name('fixture.cpp').read_text().replace('// ROUTINES',
                body(before,'prior')+body(after,'current')))
binary = work/'audit'
subprocess.run(['clang++','-std=c++17','-O2','-fsanitize=address,undefined',test,'-o',binary],check=True)
subprocess.run([binary],check=True)
