#include "touch_overlay.h"
#include <cassert>
#include <cstdio>
#include <cmath>

int main() {
    using namespace sa2_touch;
    for (auto size : {std::pair{736u, 372u}, std::pair{1024u, 744u}}) {
        const unsigned w = size.first, h = size.second;
        auto o = create(nullptr, nullptr);
        set_size(o, w, h);
        auto finger = [&](uint32_t type, SDL_FingerID id, float x, float y) {
            SDL_Event e{};
            e.type = type;
            e.tfinger.touchID = 1;
            e.tfinger.fingerID = id;
            e.tfinger.x = x / w;
            e.tfinger.y = y / h;
            assert(handle_event(o, e));
        };
        float x, y;
        sa2_input::PadState state;
        control_centre(o, w, h, Control::A, &x, &y);
        finger(SDL_EVENT_FINGER_DOWN, 1, 100, 200);
        finger(SDL_EVENT_FINGER_MOTION, 1, 250, 200);
        finger(SDL_EVENT_FINGER_DOWN, 2, x, y);
        pad(o, &state);
        assert(state.connected && state.lx > 32000 && state.buttons == 0x1000);
        control_centre(o, w, h, Control::B, &x, &y);
        finger(SDL_EVENT_FINGER_MOTION, 2, x, y);
        pad(o, &state);
        assert(state.buttons == 0x2000);
        finger(SDL_EVENT_FINGER_CANCELED, 1, 250, 200);
        finger(SDL_EVENT_FINGER_UP, 2, x, y);
        pad(o, &state);
        assert(!state.lx && !state.ly && !state.buttons);
        for (auto c : {Control::Start, Control::LT, Control::RT}) {
            control_centre(o, w, h, c, &x, &y);
            finger(SDL_EVENT_FINGER_DOWN, 3, x, y);
            pad(o, &state);
            assert(c == Control::Start ? state.buttons == 16
                   : c == Control::LT  ? state.lt == 255
                                       : state.rt == 255);
            finger(SDL_EVENT_FINGER_UP, 3, x, y);
        }
        Settings config;
        config.precision_touch = true;
        set_settings(o,config);
        float ax,ay,bx,by;
        control_centre(o,w,h,Control::A,&ax,&ay);
        control_centre(o,w,h,Control::B,&bx,&by);
        finger(SDL_EVENT_FINGER_DOWN,4,ax,ay);
        finger(SDL_EVENT_FINGER_DOWN,5,120,190);
        assert(stick_origin(o,&x,&y));
        assert(std::abs(x*w-120)<.1f && std::abs(y*h-190)<.1f);
        for (int i=0;i<10;i++) {
            float t=.5f+(i%2?.01f:-.01f);
            finger(SDL_EVENT_FINGER_MOTION,4,ax+(bx-ax)*t,ay+(by-ay)*t);
            pad(o,&state);
            assert(state.buttons==0x1000);
        }
        finger(SDL_EVENT_FINGER_MOTION,4,bx,by);
        pad(o,&state);
        assert(state.buttons==0x2000);
        // A long swipe must not require retracing the entire swipe to turn.
        float radius = stick_radius(o, w, h);
        float edge = 120 + 2.5f * radius;
        finger(SDL_EVENT_FINGER_MOTION, 5, edge, 190);
        pad(o, &state);
        assert(state.lx == 32767 && !state.ly && state.buttons == 0x2000);
        assert(stick_origin(o, &x, &y));
        assert(std::abs(x*w - (edge-radius)) < .1f && std::abs(y*h-190) < .1f);
        finger(SDL_EVENT_FINGER_MOTION, 5, edge-1.6f*radius, 190);
        pad(o, &state);
        assert(state.lx < -19000 && state.buttons == 0x2000);
        finger(SDL_EVENT_FINGER_CANCELED,5,120,190);
        assert(!stick_origin(o,&x,&y));
        deactivate(o);
        pad(o, &state);
        assert(!state.connected);
        destroy(o);
    }
    puts("multitouch OK");
}
