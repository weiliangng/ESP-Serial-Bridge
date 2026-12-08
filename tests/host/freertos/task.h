#pragma once
extern unsigned hostDelayCalls;
inline void vTaskDelay(unsigned) { ++hostDelayCalls; }
inline unsigned uxTaskGetStackHighWaterMark(void *) { return 1200; }
inline unsigned uxTaskPriorityGet(void *) { return 2; }
