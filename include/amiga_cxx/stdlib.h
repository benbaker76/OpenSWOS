#pragma once
extern "C" {
#include_next <stdlib.h>
}
extern "C" { int rand(void); void exit(int) __attribute__((noreturn)); void abort(void) __attribute__((noreturn)); }
#undef NULL
#define NULL __null
