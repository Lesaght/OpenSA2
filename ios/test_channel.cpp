#include "frame_channel.h"
#include <cassert>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <unistd.h>

int main() {
    int signal[2];
    assert(pipe(signal)==0);
    std::thread writer([&]{
        uint32_t capacity=1024;
        auto *data=static_cast<uint8_t *>(malloc(capacity));
        for(unsigned seq=0;seq<2000;seq++) {
            const unsigned length=1+(seq*17)%1024;
            assert(length<=capacity);
            memset(data,seq&255,length);
            assert(ios_publish_frame(signal[1], &data, &capacity, length));
        }
        free(data);
    });
    for(unsigned seq=0;seq<2000;seq++){
        char token=0;
        assert(read(signal[0],&token,1)==1 && token=='V');
        size_t used=0;
        auto *data=ios_consume_frame(&used);
        assert(data && used==1+(seq*17)%1024);
        if(seq%5==0)std::this_thread::yield();
        for(size_t j=0;j<used;j++) assert(data[j]==(seq&255));
        ios_release_frame();
    }
    writer.join();
    auto *data=static_cast<uint8_t *>(malloc(32));
    uint32_t capacity=32;
    assert(ios_publish_frame(signal[1], &data, &capacity, 32));
    assert(ios_publish_frame(signal[1], &data, &capacity, 32));
    std::thread blocked([&]{assert(!ios_publish_frame(signal[1], &data, &capacity, 32));});
    ios_close_channel();
    blocked.join();
    free(data);
    close(signal[0]);
    close(signal[1]);
}
