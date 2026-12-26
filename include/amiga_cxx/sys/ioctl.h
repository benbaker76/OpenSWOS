#pragma once
#define FIONBIO 0x8004667EL
extern "C" int ioctl(int, unsigned long, ...);
