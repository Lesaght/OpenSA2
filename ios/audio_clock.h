#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

// The recorder timestamps PCM in guest microseconds. A busy level may advance
// only 50 ms during a 90 ms display frame. Compensate for sustained shortfalls
// with stereo overlap-add instead of lowering the pitch of all game audio.
class AudioClock {
    uint64_t previous = 0;
    double average = 1;
    std::vector<float> output;

  public:
    void reset() {
        previous = 0;
        average = 1;
    }
    const std::vector<float> &fit(const std::vector<float> &pcm, uint64_t now, int queuedFrames) {
        const int n = int(pcm.size() / 2);
        const uint64_t elapsed = now - previous;
        bool discontinuity = !previous || elapsed > 300000000;
        previous = now;
        if (discontinuity || n < 480 || n > 4800) {
            average = 1;
            return pcm;
        }
        const double ratio = double(elapsed) * 0.000048 / n;
        average += 0.25 * (std::clamp(ratio, 0.5, 3.0) - average);
        if (average < 1.025 || queuedFrames >= 4800)
            return pcm;
        // Hold one short block of headroom. Once the device catches up,
        // hand the next block straight to SDL with no sample changes.
        int extra = int(n * (average - 1)) + (1152 - queuedFrames) / 3;
        extra = std::min({extra, 2 * n, 7200 - n - queuedFrames});
        if (extra < 96)
            return pcm;
        constexpr int fade = 128;
        const int split = n * 2 / 3;
        const int maxLag = std::min({split - fade, extra + 48, 960});
        int lag = 96;
        float best = std::numeric_limits<float>::max();
        // Seek a splice with similar waveform in both channels. The same
        // position for L and R preserves spatial relationships.
        for (int d = std::max(96, maxLag / 3); d <= maxLag; d++) {
            float cost = 0;
            for (int j = 0; j < fade * 2; j += 4) {
                int k = (split - fade) * 2 + j;
                float l = pcm[k] - pcm[k - 2 * d], r = pcm[k + 1] - pcm[k + 1 - 2 * d];
                cost += l * l + r * r;
            }
            if (cost < best) {
                best = cost;
                lag = d;
            }
        }
        if (lag < fade && extra >= fade)
            lag = fade;
        const int repeats = std::min((extra + lag / 2) / lag, (7200 - n) / lag);
        if (repeats < 1)
            return pcm;
        output.assign(pcm.begin(), pcm.begin() + 2 * split);
        const int overlap = std::min(lag, fade);
        for (int rep = 0; rep < repeats; rep++) {
            auto tail = output.end() - 2 * overlap;
            for (int j = 0; j < 2 * overlap; j++) {
                float a = float(j / 2 + 1) / (overlap + 1);
                tail[j] += a * (pcm[2 * (split - overlap - lag) + j] - tail[j]);
            }
            output.insert(output.end(), pcm.begin() + 2 * (split - lag), pcm.begin() + 2 * split);
        }
        output.insert(output.end(), pcm.begin() + 2 * split, pcm.end());
        return output;
    }
};
