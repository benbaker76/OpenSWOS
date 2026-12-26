#pragma once
#include <sys/types.h>
extern "C" int close(int);
inline pid_t getpid() { return 1; }
