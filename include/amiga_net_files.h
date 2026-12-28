/* amiga_net_files.h -- a file for the online lobby on the Amiga (src/amiga_net_lobby.c). */
#ifndef AMIGA_NET_FILES_H
#define AMIGA_NET_FILES_H
#include "swos_types.h"
/* A file of the game, unpacked, in a buffer of its own (free it); NULL if it is not there. Not
 * LoadFileEx: that stages through the frontbuffer, which is the lobby's screen. */
uint8_t *AmigaNet_ReadFile(const char *name, uint32_t *size);
#endif
