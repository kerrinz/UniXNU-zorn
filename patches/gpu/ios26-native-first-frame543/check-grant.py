"""Replay v542's checked grant fixture using both current native admission functions."""
from pathlib import Path
import hashlib
import json
import subprocess
import sys

source, work, previous = (Path(arg).resolve() for arg in sys.argv[1:])
pin = json.loads(previous.read_bytes())['native_writer_fixture']
fixture = Path(pin['path']).read_bytes()
assert hashlib.sha256(fixture).hexdigest() == pin['sha256']
stub = fixture.decode()
scene = (source/'ZornUiSceneService269.cpp').read_text()
for begin, old_end, new_end in (
    ('template<class Port, class Wait, class Copy, class OwnsFront>', '#include <cstring>', 'struct TwoTeLive510'),
    ('        const uint64_t activeDeadlineUs', '        const bool retained=native', '        out[R::Status] = R::WriterUnavailable;'),
):
    start = stub.index(begin)
    first = scene.index(begin)
    stub = stub[:start] + scene[first:scene.index(new_end,first)] + stub[stub.index(old_end,start):]
work.mkdir(parents=True, exist_ok=True)
test = work/'native-writer.cpp'
test.write_text(stub)
binary = work/'native-writer'
subprocess.run(['clang++','-std=c++17','-fsanitize=address,undefined','-I',source,test,'-o',binary],check=True)
subprocess.run([binary],check=True,timeout=10)
