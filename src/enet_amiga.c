/*
 * enet_amiga.c -- ENet's platform file on the Amiga, in place of third_party/enet/unix.c: the
 * clock and the UDP socket of the matchmaking client (mm_client.c), on what GGPO-X's link uses
 * already (amiga_bsd.c: bsdsocket.library, timer.device). docs/AMIGA_NETPLAY.md, "The server".
 *
 * Only what the client's side of ENet calls: no listening, no TCP, no select. bsdsocket.library
 * has no sendmsg, so a packet's pieces are put together here.
 */
#include "swos_types.h"

#if !defined(SWOS_SDL_BUILD) && defined(SWOS_AMIGA_NETPLAY)

#include <string.h>
#include <enet/enet.h>
#include <errno.h>
#include <fcntl.h>
#include "net_clock.h"

extern uint32_t Bsd_HostByName(const char *name);

static enet_uint32 s_timeBase;
static uint8_t     s_packet[ENET_PROTOCOL_MAXIMUM_MTU];     /* one packet out, or in */

int  enet_initialize(void)          { return 0; }
void enet_deinitialize(void)        {}
enet_uint32 enet_host_random_seed(void)      { return SDL_GetTicks() * 2654435761u ^ (uint32_t)SDL_GetPerformanceCounter(); }
enet_uint32 enet_time_get(void)              { return SDL_GetTicks() - s_timeBase; }
void        enet_time_set(enet_uint32 base)  { s_timeBase = SDL_GetTicks() - base; }

/* An address as it is typed, or a name for the TCP/IP stack to look up (it may take seconds). */
int enet_address_set_host(ENetAddress *address, const char *name)
{
    uint32_t host;
    if (inet_pton(AF_INET, name, &host) != 1)
        host = Bsd_HostByName(name);
    if (!host)
        return -1;
    address->host = host;
    return 0;
}

static void to_sockaddr(struct sockaddr_in *sin, const ENetAddress *a)
{
    memset(sin, 0, sizeof *sin);
    sin->sin_len = sizeof *sin;
    sin->sin_family = AF_INET;
    if (a) {
        sin->sin_port = a->port;
        sin->sin_addr.s_addr = a->host;
    }
}

ENetSocket enet_socket_create(ENetSocketType type)
{
    return type == ENET_SOCKET_TYPE_DATAGRAM ? socket(AF_INET, SOCK_DGRAM, 0) : ENET_SOCKET_NULL;
}

int enet_socket_bind(ENetSocket s, const ENetAddress *address)
{
    struct sockaddr_in sin;
    to_sockaddr(&sin, address);
    return bind(s, (struct sockaddr *)&sin, sizeof sin);
}

int enet_socket_get_address(ENetSocket s, ENetAddress *address)
{
    struct sockaddr_in sin;
    socklen_t n = sizeof sin;
    if (getsockname(s, (struct sockaddr *)&sin, &n) == -1)
        return -1;
    address->host = sin.sin_addr.s_addr;
    address->port = sin.sin_port;
    return 0;
}

int enet_socket_set_option(ENetSocket s, ENetSocketOption option, int value)
{
    if (option == ENET_SOCKOPT_NONBLOCK)
        return fcntl(s, F_SETFL, value ? O_NONBLOCK : 0) == -1 ? -1 : 0;
    return 0;       /* (buffer sizes, broadcast: the stack's own will do) */
}

void enet_socket_destroy(ENetSocket s)
{
    if (s != ENET_SOCKET_NULL)
        close(s);
}

int enet_socket_send(ENetSocket s, const ENetAddress *address, const ENetBuffer *buffers, size_t count)
{
    struct sockaddr_in sin;
    size_t n = 0;
    int sent;
    for (size_t i = 0; i < count; i++) {
        if (buffers[i].dataLength > sizeof s_packet - n)
            return -1;
        memcpy(s_packet + n, buffers[i].data, buffers[i].dataLength);
        n += buffers[i].dataLength;
    }
    to_sockaddr(&sin, address);
    sent = sendto(s, s_packet, (int)n, 0, (struct sockaddr *)&sin, sizeof sin);
    return sent == -1 ? (errno == EWOULDBLOCK ? 0 : -1) : sent;
}

int enet_socket_receive(ENetSocket s, ENetAddress *address, ENetBuffer *buffers, size_t count)
{
    struct sockaddr_in sin;
    socklen_t from = sizeof sin;
    int got;
    if (count != 1)                         /* (protocol.c gives one) */
        return -1;
    got = recvfrom(s, buffers[0].data, (int)buffers[0].dataLength, 0, (struct sockaddr *)&sin, &from);
    if (got == -1)
        return errno == EWOULDBLOCK || errno == ECONNREFUSED ? 0 : -1;
    if (address) {
        address->host = sin.sin_addr.s_addr;
        address->port = sin.sin_port;
    }
    return got;
}

/* enet_host_service asks this only when it is given time to wait; the game gives it none. */
int enet_socket_wait(ENetSocket s, enet_uint32 *condition, enet_uint32 timeout)
{
    (void)s;
    if (timeout)
        SDL_Delay(1);
    *condition &= ENET_SOCKET_WAIT_RECEIVE;
    return 0;
}

#endif
