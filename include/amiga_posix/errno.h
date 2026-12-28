#pragma once
/* bsdsocket.library's numbers (4.4BSD). */
#include <amiga_c_api.h>
AMIGA_C_API int Bsd_Errno(void);
#define errno        (Bsd_Errno())
#define EACCES       13
#define EINVAL       22
#define ERANGE       34
#define EWOULDBLOCK  35
#define EAGAIN       35
#define EADDRINUSE   48
#define ECONNRESET   54
#define ECONNREFUSED 61
