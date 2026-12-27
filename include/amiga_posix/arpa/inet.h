#pragma once
#include <netinet/in.h>
AMIGA_C_API int inet_pton(int, const char *, void *);
AMIGA_C_API const char *inet_ntop(int, const void *, char *, socklen_t);
