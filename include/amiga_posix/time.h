#pragma once
#include <amiga_c_api.h>
struct timespec { long tv_sec, tv_nsec; };
#define CLOCK_MONOTONIC 1
AMIGA_C_API int clock_gettime(int, struct timespec *);
