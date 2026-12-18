#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <vector>

// The supplied ADX directory contains unencrypted CRI ADX v3/v4 streams.
// Decode at the original rate, retaining the loop markers in sample frames.
struct AdxTrack {
    int rate = 0, channels = 0;
    uint32_t loopStart = 0, end = 0;
    bool looping = false;
    std::vector<int16_t> pcm;

    bool read(const char *path) {
        std::ifstream file(path, std::ios::binary | std::ios::ate);
        auto length=file.tellg();
        if (length<64 || length>64*1024*1024) return false;
        std::vector<uint8_t> in(static_cast<size_t>(length));
        file.seekg(0);
        if (!file.read(reinterpret_cast<char*>(in.data()),length)) return false;
        auto be16=[&](size_t i)->int{return in[i]*256+in[i+1];};
        auto be32=[&](size_t i)->uint32_t{return uint32_t(be16(i))*65536+be16(i+2);};
        if(be16(0)!=0x8000 || in[4]!=3 || in[5]!=18 || in[6]!=4 || in[19] ||
           (in[18]!=3 && in[18]!=4)) return false;
        size_t off=be16(2)+4;
        channels=in[7];rate=int(be32(8));end=be32(12);
        if(channels<1||channels>2||rate<8000||rate>48000||!end||end>rate*600u||
           off<24||off+((size_t(end)+31)/32)*18*channels>in.size())return false;
        const size_t marker=in[18]==3?24:36;
        looping=off>=marker+20+6 && be32(marker)==1 &&
                be32(marker+4)<be32(marker+12) && be32(marker+12)<=end;
        loopStart=looping?be32(marker+4):0;
        if(looping)end=be32(marker+12);
        const double a=std::sqrt(2.)-std::cos(2.*M_PI*be16(16)/rate), b=std::sqrt(2.)-1.;
        const double p=(a-std::sqrt((a+b)*(a-b)))/b;
        int c1=std::lround(8192*p),c2=std::lround(-4096*p*p);
        int prev[2]={},older[2]={};
        pcm.resize(size_t(end)*channels);
        for(uint32_t frame=0;frame<end;frame+=32){
            for(int ch=0;ch<channels;ch++,off+=18){
                int gain=be16(off);
                if(gain&0x8000)return false;
                for(uint32_t j=0;j<32&&frame+j<end;j++){
                    int x=(in[off+2+j/2]>>((j&1)?0:4))&15;
                    int pred=(c1*prev[ch]+c2*older[ch])>>12;
                    int sample=std::clamp(pred+(x>=8?x-16:x)*gain,-32768,32767);
                    older[ch]=prev[ch];prev[ch]=sample;pcm[(frame+j)*channels+ch]=int16_t(sample);
                }
            }
        }
        return true;
    }
};
