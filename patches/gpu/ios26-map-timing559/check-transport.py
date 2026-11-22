"""Replay immutable CDC tail fields through the production bounded append helper."""
import argparse
import base64
import hashlib
import json
from pathlib import Path
import re
import runpy
import struct
import subprocess
from tempfile import TemporaryDirectory

HERE = Path(__file__).resolve().parent
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('source', type=Path, help='Native source directory containing ZornQueueAdmission397.h')
parser.add_argument('device_record', type=Path, help='v554 device evidence with pinned raw CDC')
args = parser.parse_args()
record = json.loads(args.device_record.read_text())
raw = Path(record['raw']['path']).read_bytes()
assert hashlib.sha256(raw).hexdigest() == record['raw']['sha256']
tag = record['boot_tag']
rows = re.findall(rb'K80 GPU PROGRESS ' + tag.encode() + rb' seq=[^\r\n]+\r\n', raw)
assert len(rows) == 30
rows = [row[:-2] for row in rows]
final = rows[-1]
field_names = (b'cw549', b'wr550', b'er551', b'rt552', b'fo553', b'pf554')
fields = [re.search(b',' + name + rb'=[^,]+', final)[0] for name in field_names]
frame = b',fs555=' + base64.b64encode(bytes(40))
sample = struct.pack('<8I', 151820000,151820001,1400,3200,162590000,162590003,8800,11100)
mapping = b',mp559=' + base64.b64encode(sample)

with TemporaryDirectory() as tmp:
    driver = Path(tmp) / 'append.cpp'
    driver.write_text(r'''
#include "ZornQueueAdmission397.h"
#include "ZornCdcStream201.h"
#include <cassert>
#include <iostream>
#include <sstream>
#include <string>
int main() {
    std::string job;
    while (std::getline(std::cin, job)) {
        std::istringstream input(job);
        std::string base, field;
        std::getline(input, base, '\t');
        base += "\r\n";
        char line[ZornCdcFrame201]{};
        unsigned size = base.size();
        assert(size < sizeof(line));
        memcpy(line, base.data(), size);
        while (std::getline(input, field, '\t'))
            size = ZornQueueAdmission397::append(line, sizeof(line), size, field.data(), field.size());
        assert(line[size] == 0 && line[size-2] == '\r' && line[size-1] == '\n');
        std::cout.write(line, size);
    }
}
''')
    exe = Path(tmp) / 'append'
    subprocess.run(['clang++','-std=c++17','-fsanitize=address,undefined','-I',args.source,
                    driver,'-o',exe],check=True)

    def append(jobs):
        wire = b''.join(b'\t'.join(job)+b'\n' for job in jobs)
        return subprocess.check_output([exe],input=wire).splitlines()

    # Preserve all observed rows before the ordinary-cost field was available.
    jobs = []
    for row in rows:
        prefix = row.split(b',cw549=')[0]
        tail = [frame] if b',ns535=' in prefix else []
        if b',cw549=' in row:
            tail += fields + [mapping]
        jobs.append([prefix, *tail])
    replay = append(jobs)
    assert len(replay) == 30 and mapping in replay[-1]
    # At this boundary the cost payload cannot fit. Shorter later fields can.
    prefix = rows[27].split(b',ns535=')[0]
    tight = prefix[:prefix.index(b',state=')] + b',padding='
    tight = tight.ljust(3072-2-145,b'x')
    partial, = append([[tight,*fields,mapping]])
    assert fields[0] not in partial and mapping in partial
    split = replay.copy()
    split[27] = partial
    split[-1] = split[-1].replace(mapping,b'')

decode = runpy.run_path(str(HERE/'inspect.py'))['inspect']
for capture in (replay,split):
    result = decode(capture,tag,125259432,220000000)
    assert result['successful_map_quiesce_us'] == 7400
    assert result['successful_map_dispatch_with_gate_us'] == 7900
print('Recovered both synthetic phase totals in final-packet and split-packet replays')
