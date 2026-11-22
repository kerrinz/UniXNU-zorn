#!/usr/bin/env python3
"""Exercise the linked-source screenshot producer and CDC mux admission."""
import os
from pathlib import Path
import runpy
import subprocess
import sys

source, output = (Path(arg).resolve() for arg in sys.argv[1:])
output.mkdir(exist_ok=False)
framebuffer = (source/'MiniIOMobileFramebuffer.cpp').read_text()
ufs = (source/'ZornUfsOwner26.cpp').read_text()
frame_start = framebuffer.index('void IOMobileFramebuffer::captureSerialFrame310()\n{')
frame_end = framebuffer.index('\n#endif', frame_start)
mux_start = ufs.index('struct ZornSerialProvider265 {')
mux_end = ufs.index('static void zorn_gpu_progress_cdc201(', mux_start)
fixture = output/'check.cpp'
fixture.write_text('''
#include <cassert>
#include <cstdio>
#include "ZornSerialMenu297.h"
#include "ZornPostAutoRefresh479.h"
#include "ZornEarlyDsiTiming381.h"
#include "ZornScanoutTrace348.h"

static ZornSerialShot265 zornSerialShot265;
static unsigned zornGopTransferUncertain339;
static ZornSerialMux270 zornSerialMux265;
static uint8_t kZornPlatformRecordTrial[16] = {0x49};
static bool idle = true, ended = false, post = false;
static uint64_t nowUs = 200000000;
static bool PE_parse_boot_argn(const char *, unsigned *value, unsigned) { *value = 1; return true; }
static bool zorn_serial_idle265(void *) { return idle; }
static uint64_t zornTsensTimeUS441() { return nowUs; }
static bool zorn26_early_dsi_snapshot381(uint32_t (&out)[ZornEarlyDsiTiming381::Words]) {
    out[ZornEarlyDsiTiming381::Status] = ZornScanoutTrace348::Restored;
    return ended;
}
static bool zorn26_post_refresh_snapshot479(uint32_t (&)[ZornPostAutoRefresh479::Words]) { return post; }
static unsigned zorn_gpu_progress_next201(void *, char *line, unsigned, unsigned) {
    memcpy(line, "normal\\r\\n", 8);
    return 8;
}
struct ZornUiSceneProvider269 {
    bool ready() const { return false; }
    unsigned packet(char *, unsigned, const uint8_t (&)[16]) const { return 0; }
};
static bool zorn26_serial_shot_ready265() { return zornSerialShot265.ready(); }
static unsigned zorn26_serial_shot_packet265(char *out, unsigned cap, unsigned offset,
                                            const uint8_t (&tag)[16]) {
    return zornSerialShot265.packet(out, cap, offset, tag);
}
struct IOMobileFramebuffer {
    uint32_t pixels[144 * 320]{};
    void *fZornLiveScanout348 = nullptr;
    uint32_t *fBase = pixels;
    uint32_t fPanelWidth = 144, fPanelHeight = 320, fRowBytes = 144 * 4;
    size_t fZornCheckedExtent265 = sizeof(pixels);
    uint32_t fZornLastShownRecord310[16]{};
    void captureSerialFrame310();
};
''' + framebuffer[frame_start:frame_end] + '\n' + ufs[mux_start:mux_end] + '''
int main(int argc, char **argv) {
    assert(argc == 2);
    char packet[3072];
    IOMobileFramebuffer fb;
    fb.captureSerialFrame310();
    assert(!zornSerialShot265.state);
    for (unsigned i = 0; i != 28; ++i)
        assert(zorn_gpu_serial_next265(nullptr, packet, sizeof(packet), i) == 8);
    assert(!zornSerialShot265.state);
    assert(zorn_gpu_serial_next265(nullptr, packet, sizeof(packet), 28) == ZORN_CDC_PENDING270);
    ended = post = true;
    assert(zorn_gpu_serial_next265(nullptr, packet, sizeof(packet), 28) == 8);
    assert(zornSerialShot265.state == 1);
    assert(zorn_gpu_serial_next265(nullptr, packet, sizeof(packet), 29) == 8);
    assert(zorn_gpu_serial_next265(nullptr, packet, sizeof(packet), 30) == ZORN_CDC_PENDING270);
    nowUs = 250000000;
    assert(!zorn_gpu_serial_next265(nullptr, packet, sizeof(packet), 30));
    fb.captureSerialFrame310(); // No completed copy ledger.
    assert(!zornSerialShot265.ready());
    fb.fZornLastShownRecord310[0] = 2;
    fb.fZornLastShownRecord310[1] = 65;
    fb.fZornLastShownRecord310[3] = 1;
    fb.fZornLastShownRecord310[9] = 1;
    fb.fZornLastShownRecord310[13] = 144;
    fb.fZornLastShownRecord310[14] = 320;
    fb.fZornLiveScanout348 = &fb;
    fb.captureSerialFrame310();
    assert(!zornSerialShot265.ready());
    fb.fZornLiveScanout348 = nullptr;
    zornGopTransferUncertain339 = 1;
    fb.captureSerialFrame310();
    assert(!zornSerialShot265.ready());
    zornGopTransferUncertain339 = 0;
    fb.pixels[0] = 0xff010203;
    fb.pixels[316 * 144 + 141] = 0xff040506;
    fb.captureSerialFrame310();
    assert(zornSerialShot265.ready());
    fb.pixels[0] = 0;
    fb.captureSerialFrame310();
    auto *out = fopen(argv[1], "wb");
    assert(out);
    for (unsigned i = 30; i != 37; ++i) {
        const unsigned bytes = zorn_gpu_serial_next265(nullptr, packet, sizeof(packet), i);
        assert(bytes > 48 && bytes <= sizeof(packet) && !memcmp(packet, "K80SH265", 8));
        assert(fwrite(packet, 1, bytes, out) == bytes);
    }
    assert(!fclose(out));
    assert(!zorn_gpu_serial_next265(nullptr, packet, sizeof(packet), 37));
}
''')
binary = output/'check'
wire = output/'shot.wire'
command = ('/usr/bin/clang++', '-std=c++17', '-O1', '-fsanitize=address,undefined',
           '-I', str(source), str(fixture), '-o', str(binary))
subprocess.run(command, check=True)
subprocess.run((binary, wire), env=os.environ | {'ASAN_OPTIONS': 'symbolize=0'}, check=True)
sys.path.insert(0, str(Path(__file__).resolve().parents[3]/'scripts'))
from inspect_ios26_gpu_shot265 import split_stream
from inspect_ios26_ft313 import LAYOUTS, PANIC_MAGIC

tag = '49' + '00' * 15
shot = wire.read_bytes()
normal, pixels, report = split_stream(shot, tag)
assert not normal and report['complete'] and report['packet_count'] == 7
assert (report['width'], report['height']) == (48, 104)
assert pixels[16:20] == bytes.fromhex('030201ff')
assert pixels[16+(48*104-1)*4:20+(48*104-1)*4] == bytes.fromhex('060504ff')
inspect = runpy.run_path(str(Path(__file__).with_name('inspect.py')))
magic, size = LAYOUTS[370]
physical = (magic + b'\r\n').ljust(size, b'\0')
mixed = b'progress\r\n' + shot[:3072] + physical + shot[3072:] + PANIC_MAGIC
rest, recovered, mixed_report = inspect['separate_shots'](mixed, tag, 370)
assert rest == b'progress\r\n' + physical + PANIC_MAGIC
assert recovered == pixels and mixed_report == report
inspect['save_png'](output/'shot.png', recovered, mixed_report)
print('PASS post-restore full-frame capture, seven CDC chunks and existing verifier')
