"""Compare both production insertions against independent expected range order."""
from pathlib import Path
import subprocess
import sys

before, after, work = map(Path, sys.argv[1:])
work.mkdir(parents=True, exist_ok=True)
def extract(text, first, last):
    return text[text.index(first):text.index(last, text.index(first))]

text = (before/'direct-runtime/ZornGen7DirectVm26.cpp').read_text()
common = extract(text, 'static void reverse(', 'IOReturn ZornGen7DirectVm26::bindVisibility')
common += extract(text, 'size_t ZornGen7DirectVm26::rangeLowerBound', 'bool ZornGen7DirectVm26::rangeOverlaps')
methods = []
for directory, name in ((before, 'previous'), (after, 'candidate')):
    body = (directory/'direct-runtime/ZornGen7DirectVm26.cpp').read_text()
    methods.append(extract(body, 'void ZornGen7DirectVm26::insert(', 'void ZornGen7DirectVm26::erase(')
                   .replace('::insert(', '::'+name+'('))
fixture = Path(__file__).with_name('fixture.cpp').read_text()
src = work/'range-insert.cpp'
src.write_text(fixture.replace('// PRODUCTION', common + ''.join(methods)))
binary = work/'range-insert'
subprocess.run(['clang++','-std=c++17','-O2','-fsanitize=address,undefined',src,'-o',binary],check=True)
subprocess.run([binary],check=True)
