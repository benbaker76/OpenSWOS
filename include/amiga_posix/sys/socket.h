#pragma once
/* bsdsocket.library's (4.4BSD): the length byte, then the family. */
#include <stdint.h>
#include <sys/types.h>
#include <amiga_c_api.h>
typedef int socklen_t;
struct sockaddr { uint8_t sa_len, sa_family; char sa_data[14]; };
#define AF_INET      2
#define SOCK_DGRAM   2
#define SOL_SOCKET   0xFFFF
#define SO_REUSEADDR 4
AMIGA_C_API int socket(int, int, int);
AMIGA_C_API int bind(int, const struct sockaddr *, socklen_t);
AMIGA_C_API int getsockname(int, struct sockaddr *, socklen_t *);
AMIGA_C_API int setsockopt(int, int, int, const void *, socklen_t);
AMIGA_C_API int sendto(int, const void *, int, int, const struct sockaddr *, socklen_t);
AMIGA_C_API int recvfrom(int, void *, int, int, struct sockaddr *, socklen_t *);
