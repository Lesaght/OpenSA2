#include "touch_pad.h"
#include <cassert>
#include <cstdio>

int main() {
    TouchPad pad;
    uint64_t time = 0;
    auto read = [&]{ return pad.sample(time += 16666667); };
    sa2_di_pad p{};
    assert(read().connected);
    for (int i=0;i<60;i++) {
        p.lx = (i&1)?2000:-2000;
        pad.publish(p);
        assert(!read().lx);
    }
    int previous=0;
    for(int i=1;i<=100;i++){
        p.lx=int16_t(i*32767/100);
        pad.publish(p);
        auto v=read();
        assert(v.lx>=previous && v.ly==0);
        previous=v.lx;
    }
    assert(read().lx>32000);
    p.lx = 0;
    pad.publish(p);
    assert(!read().lx);
    p.lx=16384;
    pad.publish(p);
    int half=read().lx;
    assert(half>14000 && half<20500);
    int low=half,high=half;
    for(int i=0;i<30;i++){
        p.lx=16384+(i%2?1000:-1000);
        pad.publish(p);
        int value=read().lx;
        low=std::min(low,value);high=std::max(high,value);
    }
    assert(high-low<1000);
    printf("Half throw %d, filtered +/-1000 spread %d\n",half,high-low);
    p.lx=-32767;
    pad.publish(p);
    assert(read().lx<-26000);
    p.buttons=0x1000;p.lt=255;
    pad.publish(p);
    p.buttons=p.lt=0;
    pad.publish(p);
    auto tap=read();
    assert(tap.buttons==0x1000 && tap.lt==255 && tap.lx<0);
    auto release=read();
    assert(!release.buttons && !release.lt && release.packet!=tap.packet);
    p.buttons=0x1000;
    pad.publish(p);
    assert(read().buttons==0x1000);
    p.buttons=0;
    pad.publish(p);
    p.buttons=0x3000;
    pad.publish(p);
    assert(read().buttons==0x2000);
    assert(read().buttons==0x3000);
    assert(read().buttons==0x3000);
    p.buttons=0x2000;
    pad.publish(p);
    pad.publish({},true);
    auto cancelled=read();
    assert(!cancelled.buttons && !cancelled.lx && !cancelled.ly);
    // A small correction at speed must clear the PC axis deadzone.
    p = {};
    p.lx = 5200;
    p.ly = 32350;
    pad.publish(p);
    auto steer = read();
    assert(steer.lx > 11000 && steer.ly > 29000);
    assert(std::hypot(steer.lx, steer.ly) <= 32768);
    p.ly = -32350;
    pad.publish(p);
    assert(pad.sample(time+1000).ly < -29000);
    pad.publish({});
    p.lx = 1000;
    p.ly = 32700;
    pad.publish(p);
    auto straight = read();
    assert(straight.lx < 9000 && straight.ly > 31500);
    pad.publish({});
    p.lx = p.ly = 23170;
    pad.publish(p);
    auto diagonal = read();
    assert(diagonal.lx == diagonal.ly && diagonal.ly >= 23169);
    puts("touch response OK");
}
