#!/usr/bin/env python3
"""Exercise the production display-tail gate with the real CDC deferral path."""
from pathlib import Path
import subprocess
import sys

source, work = (Path(arg).resolve() for arg in sys.argv[1:])
work.mkdir(parents=True, exist_ok=True)
text = (source/'ZornUfsOwner26.cpp').read_text()
start = text.index('static bool zorn_cdc_defer_display_summary507(')
end = text.index('static unsigned zorn_gpu_serial_next265(', start)
assert text.index('return ZORN_CDC_PENDING270;', end) < text.index('return zornSerialMux265.next(', end)
test = work/'cdc-display-tail.cpp'
test.write_text('''#include "ZornCdcLate270.h"
#include <cassert>
#include <cstdio>
''' + text[start:end] + '''
static unsigned next(void *pending, char *bytes, unsigned, unsigned) {
    if (*static_cast<bool *>(pending)) return ZORN_CDC_PENDING270;
    bytes[0] = 'x';
    return 1;
}
int main() {
    assert(!zorn_cdc_defer_display_summary507(false,28,210000000,false,false,false));
    assert(!zorn_cdc_defer_display_summary507(true,27,210000000,false,false,false));
    assert(zorn_cdc_defer_display_summary507(true,28,210000000,false,false,false));
    assert(zorn_cdc_defer_display_summary507(true,29,249999999,true,true,false));
    assert(!zorn_cdc_defer_display_summary507(true,29,250000000,false,false,false));
    assert(!zorn_cdc_defer_display_summary507(true,29,210000000,true,false,false));
    assert(!zorn_cdc_defer_display_summary507(true,29,210000000,true,true,true));
    assert(!zorn_cdc_defer_display_summary507(true,30,210000000,false,false,false));

    ZornCdcStream201 stream{};
    bool pending = false;
    assert(zorn_cdc_next270(&stream,true,false,0,next,&pending) == 1);
    pending = true;
    assert(zorn_cdc_next270(&stream,true,false,1,next,&pending) == 0);
    assert(stream.frames == 1 && stream.total == 1);
    pending = false;
    assert(zorn_cdc_next270(&stream,true,true,1,next,&pending) == 0);
    assert(zorn_cdc_next270(&stream,true,false,1,next,&pending) == 1);
    assert(stream.frames == 2 && stream.total == 2);
    std::puts("PASS v507 bounded display tail, GPU gates, no progress count or DMA buffer change while pending");
}
''')
binary = work/'cdc-display-tail'
subprocess.run(['clang++','-std=c++17','-fsanitize=address,undefined','-I',str(source),
                str(test),'-o',str(binary)],check=True)
subprocess.run([str(binary)],check=True)
