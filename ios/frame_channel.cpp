#include "frame_channel.h"
#include <cerrno>
#include <condition_variable>
#include <cstdlib>
#include <mutex>
#include <unistd.h>

namespace {
struct Block {
    uint8_t *data = nullptr;
    uint32_t capacity = 0, size = 0;
};
struct Channel {
    std::mutex mutex;
    std::condition_variable available;
    bool closed = false;
    Block slots[2];
    unsigned writeIndex = 0, readIndex = 0, used = 0;
};
Channel &channel() {
    // Lives as long as the detached game thread.
    static auto *queue = new Channel;
    return *queue;
}
} // namespace

int ios_publish_frame(int fd, uint8_t **data, uint32_t *capacity, uint32_t bytes) {
    if (!bytes)
        return 1;
    auto &q = channel();
    {
        std::unique_lock lock(q.mutex);
        q.available.wait(lock, [&] { return q.closed || q.used < 2; });
        if (q.closed) return 0;
        auto &slot = q.slots[q.writeIndex];
        if (!slot.data) {
            slot.capacity = 4u << 20;
            slot.data = static_cast<uint8_t *>(malloc(slot.capacity));
            if (!slot.data)
                return 0;
        }
        std::swap(*data, slot.data);
        std::swap(*capacity, slot.capacity);
        slot.size = bytes;
        q.writeIndex ^= 1;
        ++q.used;
    }
    ssize_t result;
    do {
        result = write(fd, "V", 1);
    } while (result < 0 && errno == EINTR);
    return result == 1;
}
const uint8_t *ios_consume_frame(size_t *bytes) {
    auto &q = channel();
    std::lock_guard lock(q.mutex);
    if (!q.used)
        return nullptr;
    const auto &slot = q.slots[q.readIndex];
    *bytes = slot.size;
    return slot.data;
}
void ios_release_frame() {
    auto &q = channel();
    {
        std::lock_guard lock(q.mutex);
        q.readIndex ^= 1;
        --q.used;
    }
    q.available.notify_one();
}

void ios_close_channel() {
    auto &q = channel();
    {
        std::lock_guard lock(q.mutex);
        q.closed = true;
    }
    q.available.notify_all();
}
