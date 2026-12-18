#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif
// Read by the guest thread only at a level frame boundary.
int ios_min_stage_ticks(void);
#ifdef __cplusplus
}

enum class FrameMode { Auto, Eco, Smooth };
enum class Heat { Normal, Warm, Hot, Critical };
struct PowerProfile {
    int fps;
    int shortSide;
};
constexpr PowerProfile powerProfile(FrameMode mode, Heat heat, bool lowPower) {
    // Manual 60 FPS sheds GPU work by reducing resolution only.
    const bool capAt30 = mode == FrameMode::Eco ||
        (mode == FrameMode::Auto && (lowPower || heat >= Heat::Warm));
    if (heat >= Heat::Hot) return {capAt30 ? 30 : 60, 540};
    if (capAt30) return {30, 648};
    return {60, heat == Heat::Warm ? 648 : 720};
}

// Outside levels the guest still needs every 60 Hz update. Predict the next
// interval from the last one and omit only alternate back-buffer draws.
// Two-tick level frames already cover a full 30 Hz interval.
class DisplayCadence {
    uint64_t previous = 0;
    bool skipped = false;
public:
    bool drawNext(uint64_t us, int fps) {
        const bool single = us > previous && us - previous < 25000;
        previous = us;
        skipped = fps == 30 && single && !skipped;
        return !skipped;
    }
};
#endif
