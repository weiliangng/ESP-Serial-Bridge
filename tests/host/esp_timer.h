#pragma once
#include <stdint.h>
extern uint64_t hostUs;
inline int64_t esp_timer_get_time() { return static_cast<int64_t>(hostUs); }
