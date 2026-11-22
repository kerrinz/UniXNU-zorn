#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include "HoujiPresent26.h"

constexpr size_t PAGE_SIZE = 16384;
constexpr unsigned CacheLine = 64;
constexpr uintptr_t Base = 0x400000;
constexpr uint32_t Stride = 4608;
constexpr uint32_t Height = 2436;

struct minisurf_result {
    uint32_t width, height, bytesPerRow, allocSize, offset;
    unsigned bytesPerElement, planeCount, elementWidth, elementHeight;
};
struct MiniIOSurface {
    minisurf_result info{1125, Height, Stride, Stride * Height, 0, 4, 0, 1, 1};
    uintptr_t base = Base;
    uintptr_t kpixels = Base;
    size_t capacity = Stride * Height;
    uint32_t sid = 1;
};

struct CacheTrace {
    uintptr_t first = 0, last = 0, nonCacheablePage = 0, devicePage = 0;
    unsigned attributes = 0, lines = 0, barriers = 0;
};
static CacheTrace trace;

struct HoujiCache26 {
    unsigned attribute(uintptr_t address) {
        ++trace.attributes;
        uintptr_t page = address & ~(PAGE_SIZE - 1);
        if (page == trace.devicePage) return 0;
        return page == trace.nonCacheablePage ? 0x44 : 0xff;
    }
    void cleanInvalidate(uintptr_t address) {
        assert(address % CacheLine == 0);
        if (trace.lines == 0) trace.first = address;
        trace.last = address;
        ++trace.lines;
    }
    void barrier() { ++trace.barriers; }
};

static bool houji26SurfaceStorage(const MiniIOSurface &s, uintptr_t &base, size_t &capacity)
{
    base = s.base;
    capacity = s.capacity;
    return true;
}

#define __builtin_arm_rsr64(register_name) (4ULL << 16)
#include "source.inc"

static void rect(uint8_t *swap, unsigned layer, int x, int y, int width, int height)
{
    const int32_t words[]{x, y, width, height};
    memcpy(swap + SWAP_SOURCE(layer), words, sizeof(words));
}

static void expectRows(ZornCacheRows rows, unsigned first, unsigned end)
{
    assert(rows.first == first && rows.end == end);
}

static auto acquireForFrame(const uint8_t *swap, MiniIOSurface *const (&surfaces)[SWAP_LAYERS],
                            const void *fRecBase, bool fRecDone)
{
    #include "attempt.inc"
    #include "callback.inc"
    assert(acquire(surfaces[0]));
    assert(acquire(surfaces[1]));
    assert(acquire(surfaces[2]));
    return synchronizedCount;
}

int main()
{
    MiniIOSurface source, distinct;
    distinct.base = distinct.kpixels = Base * 8;
    assert(source.sid == distinct.sid);
    uint8_t swap[SWAP_SOURCE(SWAP_LAYERS)]{};
    MiniIOSurface *surfaces[SWAP_LAYERS]{&source, &source, &distinct, nullptr};
    rect(swap, 0, 1, 120, 1000, 33);
    rect(swap, 1, 12, 300, 100, 20);
    rect(swap, 2, 0, 50, 100, 2);
    expectRows(zorn26CacheRows(&source, swap, surfaces, false), 120, 320);
    expectRows(zorn26CacheRows(&source, swap, surfaces, true), 0, Height);
    expectRows(zorn26CacheRows(&distinct, swap, surfaces, true), 50, 52);

    rect(swap, 1, 0, 0, 0, 0);
    expectRows(zorn26CacheRows(&source, swap, surfaces, false), 0, Height);
    rect(swap, 1, 0, INT32_MAX, 1, INT32_MAX);
    expectRows(zorn26CacheRows(&source, swap, surfaces, false), 0, Height);
    rect(swap, 1, 0, Height - 1, 1, 1);
    expectRows(zorn26CacheRows(&source, swap, surfaces, false), 120, Height);
    rect(swap, 1, 12, 300, 100, 20);

    constexpr unsigned fullLines = Stride * Height / CacheLine;
    constexpr unsigned croppedLines = Stride * 200 / CacheLine;
    assert(houji26AcquireSurface(&source, 0, Height));
    assert(trace.lines == fullLines && trace.barriers == 1);
    trace = {};
    assert(houji26AcquireSurface(&source, 120, 320));
    assert(trace.first == Base + 120 * Stride && trace.last == Base + 320 * Stride - CacheLine);
    assert(trace.lines == croppedLines && trace.barriers == 1);

    trace = {};
    trace.nonCacheablePage = (Base + 120 * Stride + PAGE_SIZE) & ~(PAGE_SIZE - 1);
    assert(houji26AcquireSurface(&source, 120, 320));
    assert(trace.lines == croppedLines - PAGE_SIZE / CacheLine && trace.barriers == 1);
    trace = {};
    trace.devicePage = (Base + 319 * Stride) & ~(PAGE_SIZE - 1);
    assert(!houji26AcquireSurface(&source, 120, 320));
    assert(trace.attributes > 1 && trace.lines == 0 && trace.barriers == 0);

    trace = {};
    assert(acquireForFrame(swap, surfaces, nullptr, false) == 2);
    assert(trace.lines == croppedLines + 2 * Stride / CacheLine && trace.barriers == 2);
    trace = {};
    assert(acquireForFrame(swap, surfaces, &trace, false) == 2);
    assert(trace.lines == fullLines + 2 * Stride / CacheLine && trace.barriers == 2);
    trace = {};
    assert(acquireForFrame(swap, surfaces, &trace, true) == 2);
    assert(trace.lines == croppedLines + 2 * Stride / CacheLine && trace.barriers == 2);

    trace = {};
    assert(!houji26AcquireSurface(&source, Height, Height + 1));
    assert(!houji26AcquireSurface(&source, 50, 50));
    source.capacity -= 1;
    assert(!houji26AcquireSurface(&source, 120, 320));
    source.info.allocSize = Stride * Height;
    source.capacity = source.info.allocSize;
    source.base += 4;
    source.kpixels += 4;
    assert(!houji26AcquireSurface(&source, 120, 320));
    source.base = source.kpixels = Base;
    source.info.bytesPerRow = 512 * 1024;
    source.info.height = 513;
    source.capacity = source.info.allocSize = source.info.bytesPerRow * source.info.height;
    assert(!houji26AcquireSurface(&source, 1, 2));
    assert(trace.attributes == 0 && trace.lines == 0 && trace.barriers == 0);

    printf("{\"full_lines\":%u,\"cropped_lines\":%u,\"cache_line_bytes\":%u,"
           "\"full_height\":%u,\"cropped_rows\":200}\n", fullLines, croppedLines, CacheLine, Height);
}
