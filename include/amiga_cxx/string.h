#pragma once
extern "C" {
#include_next <string.h>
}
inline size_t strnlen(const char *s, size_t n) { size_t i = 0; while (i < n && s[i]) i++; return i; }
#undef NULL
#define NULL __null
