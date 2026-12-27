#pragma once
#include <sys/types.h>
#include <amiga_c_api.h>
AMIGA_C_API int close(int);
static inline pid_t getpid(void) { return 1; }
