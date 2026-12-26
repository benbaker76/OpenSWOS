#pragma once
struct timespec { long tv_sec, tv_nsec; };
#define CLOCK_MONOTONIC 1
extern "C" int clock_gettime(int, struct timespec *);
