#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif
// Single producer and consumer. Payloads never leave this process. A token
// on the pipe wakes the live reader and preserves its SDL cancellation path.
int ios_publish_frame(int fd, uint8_t **data, uint32_t *capacity, uint32_t bytes);
const uint8_t *ios_consume_frame(size_t *bytes);
void ios_release_frame(void);
void ios_close_channel(void);
#ifdef __cplusplus
}
#endif
