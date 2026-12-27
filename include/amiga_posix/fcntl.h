#pragma once
#include <amiga_c_api.h>
#define F_GETFL    3
#define F_SETFL    4
#define O_NONBLOCK 4
AMIGA_C_API int fcntl(int, int, ...);
