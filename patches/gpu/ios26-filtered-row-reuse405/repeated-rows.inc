void checkRepeatedRows()
{
    constexpr int Rows = 12, Stride = 192;
    constexpr uint32_t clear = 0xdecafbad;
    std::mt19937 random(405);
    for (unsigned trial = 0; trial < 256; ++trial) {
        const int width = 65 + random() % 65, begin = 1 + trial % 4;
        const int extent = 66 + random() % 60, end = begin + extent;
        const int origin = trial % 2 ? begin : -3;
        const int inputStride = width + 4;
        std::vector<uint32_t> input(6 * inputStride);
        for (int x = 0; x < inputStride; ++x) {
            const uint32_t pixel = (x < width - 15 && trial % 2) ? 0xffabcdef : random();
            for (int y = 0; y < 6; ++y) input[y * inputStride + x] = pixel;
        }
        // An interior difference with matching endpoints, a blended row and
        // then a return to the original input must invalidate cached pixels.
        input[3 * inputStride + 19] ^= 0x00801102;
        const int64_t rows[Rows] = {0, 112, 256, 512, 512, 768, 896, 1024, 1120, 1280, 1280, 1280};
        std::vector<uint32_t> expected(Rows * Stride, clear), actual(expected);
        std::vector<uint32_t> baselineScratch(width, clear);
        std::vector<uint32_t> topScratch(width + extent + 1, clear), bottomScratch(topScratch);
        before::IOMobileFramebuffer control;
        after::IOMobileFramebuffer candidate;
        control.fPanelHeight = candidate.fPanelHeight = Rows;
        control.fRowBytes = candidate.fRowBytes = Stride * sizeof(uint32_t);
        P::Cache cache;
        P::columns(cache, {origin, end + 2, begin, end, width, 0, true}, control.fColumn, control.fColumnWeight);
        memcpy(candidate.fColumn, control.fColumn, sizeof(candidate.fColumn));
        memcpy(candidate.fColumnWeight, control.fColumnWeight, sizeof(candidate.fColumnWeight));
        const auto *src = reinterpret_cast<const uint8_t *>(input.data());
        const auto pitch = uint32_t(inputStride * sizeof(uint32_t));
        const before::RowJob original{src, reinterpret_cast<uint8_t *>(expected.data()), pitch, 1, 0, width, 6,
            origin, 0, end + 2, Rows, begin, end, 0, Rows, true, false, false, rows};
        const after::RowJob optimized{src, reinterpret_cast<uint8_t *>(actual.data()), pitch, 1, 0, width, 6,
            origin, 0, end + 2, Rows, begin, end, 0, Rows, true, false, false, rows, uint32_t(width)};
        control.drawRowsImpl(&original, 0, Rows, baselineScratch.data());
        const int cut = 3 + trial % 5;
        std::thread worker([&] { candidate.drawRowsImpl(&optimized, cut, Rows, bottomScratch.data()); });
        candidate.drawRowsImpl(&optimized, 0, cut, topScratch.data());
        worker.join();
        assert(expected == actual);
        assert(topScratch[width] != clear && bottomScratch[width] != clear);
        assert(topScratch.back() == clear && bottomScratch.back() == clear);
        for (int y = 0; y < Rows; ++y) {
            for (int x = 0; x < begin; ++x) assert(actual[y * Stride + x] == clear);
            for (int x = end; x < Stride; ++x) assert(actual[y * Stride + x] == clear);
        }
        // Model the small preexisting allocation after reuse allocation fails.
        auto withoutCache = optimized;
        withoutCache.repeatRowOffset = 0;
        std::fill(actual.begin(), actual.end(), clear);
        candidate.drawRowsImpl(&withoutCache, 0, Rows, baselineScratch.data());
        assert(expected == actual);
    }
}
