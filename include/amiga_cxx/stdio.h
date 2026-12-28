#pragma once
extern "C" {
#include_next <stdio.h>
}
extern "C" {
/* no files: GGPO's debug logs, never asked for */
inline FILE *fopen(const char *, const char *) { return 0; }
inline int fflush(FILE *) { return 0; }
inline int fclose(FILE *) { return 0; }
}
#undef NULL
#define NULL __null
