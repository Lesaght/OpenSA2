#pragma once
#include "sa2_dinput.h"

#ifdef __cplusplus
#include <algorithm>
#include <cmath>
#include <mutex>
#include <cstdint>

// The UI thread publishes positions. XInput samples the latest stick instead
// of replaying every coalesced motion event, and sees even sub-frame taps.
class TouchPad {
    std::mutex guard;
    sa2_di_pad target{}, last{};
    uint16_t pressed = 0;
    uint8_t left = 0, right = 0;
    uint64_t stamp = 0;
    float x = 0, y = 0;
    bool moving = false;
public:
    void publish(const sa2_di_pad &next, bool cancelled = false) {
        std::lock_guard lock(guard);
        if (cancelled) {
            pressed &= next.buttons;
            if (!next.lt) left = 0;
            if (!next.rt) right = 0;
        } else {
            pressed |= next.buttons & ~target.buttons;
            if (!target.lt) left = std::max(left,next.lt);
            if (!target.rt) right = std::max(right,next.rt);
        }
        target = next;
        // A lift, cancellation or return to center must never leave a tail,
        // including a lift followed by a second finger between game polls.
        if (!next.lx && !next.ly) {
            x = y = 0;
            moving = false;
        }
    }

    sa2_di_pad sample(uint64_t now) {
        std::lock_guard lock(guard);
        sa2_di_pad result = target;
        result.connected = 1;
        // Preserve the neutral edge between two quick presses. If a button
        // was held at the last poll, defer only its new press by one poll.
        const uint16_t repeat = pressed & last.buttons;
        result.buttons = (result.buttons | pressed) & ~repeat;
        pressed = repeat;
        auto consume = [](uint8_t current, uint8_t prior, uint8_t &pending) {
            if (prior && pending) return uint8_t(0);
            auto out = std::max(current,pending);
            pending = 0;
            return out;
        };
        result.lt = consume(result.lt,last.lt,left);
        result.rt = consume(result.rt,last.rt,right);

        const float tx = target.lx/32767.f, ty = target.ly/32767.f;
        const float radius = std::hypot(tx,ty);
        const float dt = stamp && now > stamp ?
            std::min(0.05f,float(now-stamp)*1e-9f) : 0.0f;
        stamp = now;
        if (radius <= (moving ? 0.055f : 0.085f)) {
            x = y = 0;
            moving = false;
        } else {
            // Suppress tiny tremors. Follow a purposeful turn within the
            // current tick. The time constant is independent of render FPS.
            float delta = std::hypot(tx-x,ty-y);
            float tau = 0.025f - 0.018f*std::clamp((delta-.03f)/.38f,0.f,1.f);
            // Adjacent catch-up ticks can be microseconds apart. Never
            // keep steering the old way after the thumb has reversed.
            const bool turn = tx*x + ty*y <= 0.f;
            float blend = moving && !turn ? -std::expm1(-dt/tau) : 1.f;
            x += blend*(tx-x);
            y += blend*(ty-y);
            moving = true;
        }
        const float length = std::hypot(x,y);
        result.lx = result.ly = 0;
        if(length > .055f) {
            // The game removes about 24% from EACH axis, then another
            // 14/225 of the remainder. Compensate per axis so a slight
            // turn at full speed survives both deadzones. Fade in the
            // offset near a cardinal direction to avoid amplifying jitter.
            const float dx = x/length, dy = y/length;
            auto offset = [](float direction) {
                return .29f * std::clamp(direction/.075f, -1.f, 1.f);
            };
            const float ox = offset(dx), oy = offset(dy);
            const float t = std::clamp((length-.055f)/.945f, 0.f, 1.f);
            // Counter the cubic response at walking speed. Reserve the
            // outer fifth for full-speed steering, ending on the unit circle.
            float gain = .39f * std::sqrt(std::min(1.f, t/.8f));
            if (t > .8f) {
                const float dot = dx*ox + dy*oy;
                const float limit = std::sqrt(1.f - ox*ox - oy*oy + dot*dot) - dot;
                gain += (limit - gain) * ((t-.8f)/.2f);
            }
            result.lx = int16_t(std::lround(32767.f * (ox + dx*gain)));
            result.ly = int16_t(std::lround(32767.f * (oy + dy*gain)));
        }
        bool changed = result.lx!=last.lx || result.ly!=last.ly || result.buttons!=last.buttons
            || result.lt!=last.lt || result.rt!=last.rt || result.connected!=last.connected;
        result.packet = last.packet + unsigned(changed);
        last = result;
        return result;
    }
};
extern "C" {
#endif
void ios_read_touch_pad(sa2_di_pad *out);
#ifdef __cplusplus
}
#endif
