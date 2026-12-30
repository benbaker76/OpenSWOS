/* importancia.h -- how much a match matters (src/mod_importancia.c, the Big Matches mod), for the mods that
 * show it: the line-ups, the supporters, the flares, the walk out, the coaches. Not in this
 * build: include/mods_absent.h. SDL. */
#ifndef IMPORTANCIA_H
#define IMPORTANCIA_H

#include "mods_absent.h"
#include <stdint.h>

enum { IMPORTANCIA_NONE = -1, IMPORTANCIA_ROUTINE, IMPORTANCIA_COMMON, IMPORTANCIA_BIG };

static inline int32_t match_level(void) { return Importancia_Level ? Importancia_Level() : IMPORTANCIA_NONE; }

#endif
