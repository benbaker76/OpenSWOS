#pragma once
#include <amiga_c_api.h>
#define FIONBIO 0x8004667EL
AMIGA_C_API int ioctl(int, unsigned long, ...);
