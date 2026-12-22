// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "../drivers/ZornAudio/ZornMpssWindow.h"
#include <cassert>
#include <cstring>

int main() {
    using ZornMpss::CopyWindow;
    constexpr auto span = CopyWindow::span;
    constexpr auto capacity = span + 16384;
    alignas(4) static uint8_t image[capacity];
    memset(image,0xaa,sizeof image);
    CopyWindow window;
    unsigned maps = 0;
    bool fail = false;
    auto map = [&](uint64_t start, uint64_t size) -> volatile uint8_t * {
        assert((!start && size == span) || (start == span && size == 16384));
        ++maps;
        return fail ? nullptr : image+start;
    };
    const uint8_t data[] = {1,2,3,4,5,6,7};
    assert(!window.write(capacity,span-3,data,sizeof data,false,map));
    assert(maps == 2 && !memcmp(image+span-3,data,sizeof data));
    assert(image[span-4] == 0xaa && image[span+4] == 0xaa);
    assert(!window.write(capacity,capacity-1,nullptr,1,true,map));
    assert(maps == 2 && !image[capacity-1]);
    assert(window.write(capacity,capacity-1,data,2,false,map) == -7);
    assert(window.write(capacity,UINT64_MAX,data,1,false,map) == -7);
    assert(window.write(capacity,0,nullptr,1,false,map) == -7 && maps == 2);
    fail = true;
    assert(window.write(capacity,0,data,1,false,map) == -12 && !window.va);
    fail = false;
    assert(!window.write(capacity,span-2,nullptr,5,true,map));
    assert(maps == 5 && image[span-3] == 1 && image[span+3] == 7);
    for (unsigned i = span-2; i < span+3; ++i) assert(!image[i]);
}
