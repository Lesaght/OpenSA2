#include "cadence.h"
#include <cassert>
#include <cstdlib>
#include <cstdio>
int main() {
    constexpr int64_t tick = 16666000;
    for (int fps=20; fps<=60; fps++) {
        int64_t debt=0, elapsed=0, simulated=0;
        int previous=1;
        for(int frame=0;frame<900;frame++){
            int64_t step=1000000000/fps;
            elapsed+=step;
            simulated+=previous*tick;
            previous=ios_stage_ticks(&debt,step,previous,tick,3);
            assert(previous>=1 && previous<=3);
            assert(std::abs(simulated-elapsed)<=3*tick);
        }
        assert(ios_stage_ticks(&debt,1000000000,previous,tick,3)==1 && !debt);
    }
    puts("cadence OK");
}
