#pragma once
#define MSG_DONTWAIT 1
int send(int fd, const void *data, size_t size, int flags);
