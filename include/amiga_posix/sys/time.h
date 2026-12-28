#pragma once
/* (ENet's unix.h asks for it, and for fd_set: no select here) */
#include <stdint.h>
typedef struct { uint32_t fds_bits[1]; } fd_set;
#define FD_ZERO(s)      ((void)((s)->fds_bits[0] = 0))
#define FD_SET(n, s)    ((void)(n), (void)(s))
#define FD_CLR(n, s)    ((void)(n), (void)(s))
#define FD_ISSET(n, s)  ((void)(n), (void)(s), 0)
