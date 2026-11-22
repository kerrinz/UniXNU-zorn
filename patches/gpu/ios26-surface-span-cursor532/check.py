"""Exercise the callback compiled into the selected kernel against a linear oracle."""
import pathlib
import subprocess
import sys
import tempfile

source = pathlib.Path(sys.argv[1]).read_text()
start = source.index('        struct SpanCursor {')
stop = source.index('        unsigned match=', start)
callback = source[start:stop]

with tempfile.TemporaryDirectory() as temp:
    directory = pathlib.Path(temp)
    test = directory / 'test.cpp'
    test.write_text("""
#include <cassert>
#include <cstdint>
#include <cstddef>
#include <vector>
static size_t reads;
struct Offset {
    uint64_t value;
    Offset(uint64_t v): value(v) {}
    operator uint64_t() const { ++reads; return value; }
};
struct Span { Offset offset; uint64_t physical, bytes; };
struct NativeAdrenoMemory {
    std::vector<Span> rows;
    const Span *spans() const { return rows.data(); }
    size_t spanCount() const { return rows.size(); }
    uint64_t bytes() const { return rows.size() * 4096; }
};
struct ZornSurfaceBacking246 {
    void *cookie;
    uint64_t bytes;
    bool (*segment)(void *,uint64_t,uint64_t *,uint64_t *);
};
void check(NativeAdrenoMemory *memory) {
""" + callback + """
    auto probe = [&](uint64_t at) {
        uint64_t physical=0, remaining=0;
        bool valid=backing.segment(backing.cookie,at,&physical,&remaining);
        for (const Span &span : memory->rows) {
            if (at>=span.offset.value && at-span.offset.value<span.bytes) {
                assert(valid && physical==span.physical+(at-span.offset.value));
                assert(remaining==span.bytes-(at-span.offset.value));
                return;
            }
        }
        assert(!valid);
    };
    for (int candidate=0;candidate<3;++candidate) {
        reads=0;
        for (const Span &span:memory->rows) {
            probe(span.offset.value);
            probe(span.offset.value+span.bytes-1);
        }
        assert(reads <= 9*memory->spanCount()+1);
    }
    probe(UINT64_MAX); probe(0);
    for (size_t i=memory->rows.size();i>0;--i) probe(memory->rows[i-1].offset.value);
    probe(4096); probe(4100);
}
int main() {
    NativeAdrenoMemory m;
    check(&m);
    for(unsigned i=0;i<1024;++i)
        m.rows.push_back({uint64_t(i)*8192, uint64_t(1025-i)*16384, 4096});
    check(&m);
}
""")
    binary = directory / 'test'
    subprocess.run(['clang++','-std=c++17','-Wall','-Wextra','-Werror',str(test),'-o',str(binary)],check=True)
    subprocess.run([str(binary)],check=True)
