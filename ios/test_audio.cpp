#include "audio_clock.h"
#include <cassert>
#include <cstdio>
int main() {
    AudioClock clock;
    uint64_t now = 1000000;
    for (int n : {0, 100, 479, 480, 799, 800, 1600, 2399, 2400, 4800, 10000}) {
        std::vector<float> block(2 * n);
        for (int i = 0; i < n; ++i) {
            block[2 * i] = std::sin(6.283185307 * 440 * i / 48000);
            block[2 * i + 1] = -block[2 * i];
        }
        clock.reset();
        for (int j = 0; j < 15; ++j) {
            now += uint64_t(n) * 1000000000 / 48000;
            assert(clock.fit(block, now, 0) == block);
        }
        for (int j = 0; j < 24; ++j) {
            now += uint64_t(n) * 2000000000 / 48000;
            auto &out = clock.fit(block, now, j % 2 ? 0 : 900);
            assert(out.size() >= block.size() && out.size() <= std::max<size_t>(14400, block.size()));
            if (n >= 480 && n <= 4800)
                assert(out.size() > block.size());
            for (size_t i = 0; i < out.size(); i += 2)
                assert(out[i] == -out[i + 1] && std::abs(out[i]) <= 1.00001);
        }
        assert(clock.fit(block, now + 400000000, 0) == block);
    }
    puts("audio clock OK");
}
