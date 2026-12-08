#pragma once
#include <deque>
#include <vector>
#include <string.h>
struct StaticQueue_t { size_t capacity, width; std::deque<std::vector<uint8_t>> data; };
using QueueHandle_t = StaticQueue_t *;
inline QueueHandle_t xQueueCreateStatic(size_t n, size_t width, uint8_t *, StaticQueue_t *q) {
    q->capacity=n;q->width=width;q->data.clear();return q;
}
inline int xQueueSend(QueueHandle_t q, const void *p, int) {
    if(q->data.size()>=q->capacity)return pdFALSE;
    const uint8_t *b=static_cast<const uint8_t *>(p);q->data.emplace_back(b,b+q->width);return pdTRUE;
}
inline int xQueuePeek(QueueHandle_t q, void *p, int) {
    if(q->data.empty())return pdFALSE;memcpy(p,q->data.front().data(),q->width);return pdTRUE;
}
inline int xQueueReceive(QueueHandle_t q, void *p, int t) {
    if(!xQueuePeek(q,p,t))return pdFALSE;q->data.pop_front();return pdTRUE;
}
