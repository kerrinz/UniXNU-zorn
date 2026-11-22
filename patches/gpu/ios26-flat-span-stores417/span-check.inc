
void checkFlatSpans()
{
    constexpr unsigned capacity = 1450;
    constexpr uint32_t guard = 0x6abcdef0, pixel = 0x12fedc34;
    alignas(8) uint32_t row[capacity];
    for (unsigned start : {2u, 3u}) {
        for (unsigned count = 0; count <= 1440; ++count) {
            std::fill(row, row + capacity, guard);
            after::fillFlatSpan(row + start, pixel, count);
            for (unsigned i = 0; i < capacity; ++i)
                assert(row[i] == (i >= start && i - start < count ? pixel : guard));
        }
    }
}
