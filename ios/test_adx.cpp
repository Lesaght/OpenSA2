#include "adx.h"
#include <cassert>
#include <cstdio>

int main(int argc, char **argv) {
    assert(argc>1);
    for (int i=1;i<argc;i++) {
        AdxTrack track;
        assert(track.read(argv[i]));
        assert(track.end*track.channels==track.pcm.size());
        assert(track.loopStart<track.end);
    }
    std::printf("Decoded %d ADX files\n",argc-1);
}
