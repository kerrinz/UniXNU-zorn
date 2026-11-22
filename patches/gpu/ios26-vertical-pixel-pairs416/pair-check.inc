
void checkPixelPairs()
{
    alignas(8) uint32_t upper[38], lower[38], actual[38];
    constexpr uint32_t guard = 0x6abcdef0;
    std::mt19937 random(416);
    for (size_t i = 0; i < 38; ++i) {
        upper[i] = random();
        lower[i] = i % 6 ? random() : upper[i];
    }
    for (unsigned alignment = 0; alignment < 8; ++alignment) {
        const auto *a = upper + (alignment & 1);
        const auto *b = lower + ((alignment >> 1) & 1);
        auto *c = actual + ((alignment >> 2) & 1);
        for (unsigned w = 0; w < 256; ++w) {
            for (unsigned first : {0u, 1u, 2u}) {
                for (unsigned width : {1u, 2u, 3u, 31u, 32u}) {
                    std::fill(actual, actual + 38, guard);
                    after::blendVerticalRows(a, b, c, first, first + width - 1, w);
                    for (unsigned i = 0; i < 37; ++i)
                        assert(c[i] == (i >= first && i < first + width ? before::blend(a[i], b[i], w) : guard));
                }
            }
        }
    }
}
